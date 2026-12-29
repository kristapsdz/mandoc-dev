/*
 * Copyright (c) Kristaps Dzonsons <kristaps@bsd.lv>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHORS DISCLAIM ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHORS BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#include "config.h"

#include <sys/ioctl.h>
#include <sys/select.h>

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

#include "main.h"
#include "roff.h"
#include "manconf.h"
#include "libpager.h"

static volatile sig_atomic_t sigwinch;
static volatile sig_atomic_t sigstop;
static volatile sig_atomic_t sigterm;

/*
 * State code returned by input processor.
 */
enum pstate_res {
	PSTATE_ERROR, /* halt: an error happened */
	PSTATE_SUSPEND, /* suspend process (control-Y) */
	PSTATE_CONTINUE, /* continue to loop on input (no change) */
	PSTATE_MORE, /* continue (requires more input, no change) */
	PSTATE_REDRAW, /* redraw the full window (state change) */
	PSTATE_REDRAW_STATE, /* redraw just status (state change) */
	PSTATE_EXIT, /* exit */
	PSTATE_EXIT_RAW, /* exit keeping current buffer */
};

/*
 * A single section within a libpager_page.
 */
struct libpager_section {
	wchar_t			*name;
	size_t			 line;
};

/*
 * A single page without a set of pages passed out of the content
 * producer. 
 */
struct libpager_page {
	wchar_t			*msec;
	wchar_t			*title;
	wchar_t			*vol;
	size_t			 line;
	struct libpager_section	*sections;
	size_t			 sectionsz;
};

struct libpager {
	void			*arg;
	size_t			 width_fixed; /* fixed width request (colunms) */
	double			 width_percent; /* percent width request */
	size_t			 width_min; /* if percent width, min (columns >0) */
	size_t			 width_max; /* if percent width, max (columns >0) */
	wchar_t			*header; /* header (or NULL) */
	wchar_t			*footer; /* footer (never NULL) */
	int			 nomarginalia; /* strip first and last lines */
	libpager_process	 process;
};

/*
 * Data passed out of the underlying manpage.
 */
struct pstate_dat {
	struct libpager_page 	*pages;
	size_t			 pagesz;
};

struct pstate {
	struct termios	  termios_input; /* original termios */
	struct pstate_dat dat; /* manpage-specific information */
	wchar_t		 *buf; /* input buffer (w/o NUL) */
	size_t		  bufsz; /* total length of buffer */
	size_t		  bufpos; /* position in buffer */
	char		 *rawbuf; /* raw read buffer */
	size_t		  rawbufsz; /* total length of rawbuf */
	size_t		  rawbufpos; /* position in rawbuf */
	size_t		  topmargin; /* screen top margin (rows) */
	size_t		  height; /* screen height (rows) */
	size_t		  wheight; /* window height (rows) */
	size_t		  width; /* screen width (columns) */
	size_t		  wwidth; /* width width (columns) */
	size_t		  custom_jump; /* saved jump size or zero */
	size_t		  linepos; /* first line in "lines" to draw */
	const char	**lines; /* raw line index in data */
	const wchar_t	**wlines; /* NUL-terminated line index in wdata */
	size_t		  linesz; /* number of lines */
	const char	 *data; /* manpage buffer */
	const char	 *enddata; /* end of manpage buffer */
	wchar_t		 *wdata; /* manpager buffer (wide character) */
	size_t		  wdatamaxsz; /* maximum length of data */
	wchar_t		 *search_buf_wc; /* wchar of search buffer */
	size_t		 *search_res; /* search results or NULL */
	size_t		  search_ressz; /* length of search_res */
	int		  search_rev; /* search is reverse */
	char		 *usermessage; /* ephemeral message for user */
};

/*
 * Convenience function to allocate and copy from multibyte to wide
 * character.  Returns zero on failure, non-zero on success.
 */
static int
mbs2wcs(wchar_t **dst, const char *src)
{
	size_t	 sz;

	if (src == NULL) {
		*dst = NULL;
		return 1;
	}

	if ((sz = mbstowcs(NULL, src, 0)) == (size_t)-1)
		return 0;
	if ((*dst = calloc(sz + 1, sizeof(wchar_t))) == NULL)
		return 0;
	if (mbstowcs(*dst, src, sz + 1) == sz)
		return 1;
	free(*dst);
	return 0;
}

/*
 * The input buffer can contain several commands bunched into itself, so
 * when popping a complete command off, the buffer needs to have the
 * command cleaned out.  Do this here: move everything on or after "isz"
 * to the beginning of the buffer.
 */
static enum pstate_res
input_buf_reset(struct pstate *st, size_t isz, enum pstate_res res)
{
	if (st->bufpos == isz) {
		st->bufpos = 0;
		return res;
	}
	wmemmove(&st->buf[0], &st->buf[isz], st->bufpos - isz);
	st->bufpos -= isz;
	return res;
}

/*
 * Shift the buffer to the left from position "pos" by "rel" characters.
 * If "pos" is off the buffer, don't shift, but adjust the position.
 * This is really only useful for backspace and line-clear.
 */
static enum pstate_res
input_buf_shift(struct pstate *st, size_t pos, size_t rel,
    enum pstate_res res)
{
	assert(rel > 0);
	if (pos <= st->bufpos - 1)
		wmemmove(&st->buf[pos - rel], &st->buf[pos],
		    st->bufpos - pos);
	st->bufpos -= rel;
	return res;
}

/*
 * Try to page up the term state, returning PSTATE_CONTINUE if the term
 * state is NOT changed or PSTATE_REDRAW if it is.
 */
static enum pstate_res
input_up(struct pstate *st, size_t offset)
{
	if (offset == 0 || st->linepos == 0)
		return PSTATE_REDRAW_STATE;

	if (st->linepos < offset)
		st->linepos = 0;
	else
		st->linepos -= offset;

	return PSTATE_REDRAW;
}

/*
 * Try to page down the term state, returning PSTATE_CONTINUE if the
 * term state is NOT changed or PSTATE_REDRAW if it is.
 */
static enum pstate_res
input_down(struct pstate *st, size_t offset)
{
	if (offset == 0 || st->linepos + st->wheight > st->linesz)
		return PSTATE_REDRAW_STATE;

	st->linepos += offset;
	return PSTATE_REDRAW;
}

/*
 * Search after the current position.  Returns PSTATE_REDRAW (found) or
 * PSTATE_REDRAW_STATE (not found).  Use PSTATE_CONTINUE for no search
 * results.
 */
static enum pstate_res
search_next(struct pstate *st)
{
	size_t	 i, j;

	if (st->search_ressz == 0)
		return PSTATE_CONTINUE;

	/* TODO: bisection search. */

	for (i = 0; i < st->search_ressz; i++) {
		j = st->search_res[i];
		if (j > st->linepos) {
			st->linepos = j;
			free(st->usermessage);
			asprintf(&st->usermessage,
			    "jumped to search line %zu/%zu",
			    i + 1, st->search_ressz);
			return PSTATE_REDRAW;
		}
	}

	free(st->usermessage);
	st->usermessage = strdup("no subsequent search lines");
	return PSTATE_REDRAW_STATE;
}

/*
 * Search before the current position.  Returns PSTATE_REDRAW (found) or
 * PSTATE_REDRAW_STATE (not found).  Use PSTATE_CONTINUE for no search
 * results.
 */
static enum pstate_res
search_previous(struct pstate *st)
{
	size_t	 i = st->search_ressz, j;

	if (st->search_ressz == 0)
		return PSTATE_CONTINUE;
	if (st->linepos == 0)
		return PSTATE_REDRAW_STATE;

	/* TODO: bisection search. */

	do {
		j = st->search_res[--i];
		if (j < st->linepos) {
			st->linepos = j;
			free(st->usermessage);
			asprintf(&st->usermessage,
			    "jumped to search line %zu/%zu",
			    i + 1, st->search_ressz);
			return PSTATE_REDRAW;
		}
	} while (i > 0);

	free(st->usermessage);
	st->usermessage = strdup("no previous search lines");
	return PSTATE_REDRAW_STATE;
}

static void
search_res_free(struct pstate *st)
{
	free(st->search_res);
	st->search_res = NULL;
	st->search_ressz = 0;
}

static void
search_free(struct pstate *st)
{
	free(st->search_buf_wc);
	st->search_buf_wc = NULL;
}

/*
 * Search the text for lines with a match.  Does nothing if
 * "st->search_buf_wc" has not been set.  It clears out any existing search
 * results and populates the "st->search_res" with results from the line
 * buffer.  THIS SHOULD BE RE-RUN WHENEVER THE LINE BUFFER CHANGES, ELSE
 * SEARCH RESULTS WILL BE MEANINGLESS. If no results are found, clears
 * "st->search_buf_wc" and "st->search_res".  The search buffer remains
 * allocated while a search is active, which is until the next search
 * happens.
 *
 * If there's a new search (i.e., search results already in place), this
 * will trigger a redraw exit code.  If there isn't, it will try to
 * minimise redraws with only a state redraw.
 */
static enum pstate_res
search_text(struct pstate *st)
{
	void		*p;
	size_t		 i; /* current line */
	const size_t	 saveressz = st->search_ressz; /* saved */

	if (st->search_buf_wc == NULL)
		return PSTATE_CONTINUE;

	/* Clear out existing search results. */

	search_res_free(st);
	free(st->usermessage);
	st->usermessage = NULL;

	if (st->search_buf_wc[0] == L'\0') {
		search_free(st);
		/* Force re-paint of old highlighted results. */
		return saveressz > 0 ? PSTATE_REDRAW :
		    PSTATE_REDRAW_STATE;
	}

	/* Search through all lines looking for a single match. */

	for (i = 0; i < st->linesz; i++) {
		if (wcsstr(st->wlines[i], st->search_buf_wc) == NULL)
			continue;
		p = reallocarray(st->search_res, st->search_ressz + 1,
		    sizeof(size_t));
		if (p == NULL)
			return PSTATE_ERROR;
		st->search_res = p;
		st->search_res[st->search_ressz++] = i;
	}

	/* If no results, remove search query. */

	if (st->search_res == NULL) {
		search_free(st);
		st->usermessage = strdup("no search results");
		/* Force re-paint of old highlighted results. */
		return saveressz > 0 ? PSTATE_REDRAW :
		    PSTATE_REDRAW_STATE;
	}

	/* Optionally jump to the location. */

	return PSTATE_REDRAW;
}

/*
 * Highlight all search results in the current window by creating a
 * buffer of ANSI escapes that set the column, output the word (in
 * reverse highlighting), then stop highlighting.  The buffer, if
 * non-empty, must be bracketed by a position save-and-restore.
 * Returns the buffer size, which is zero for no buffer (no search
 * results in the window) or <0 on error.
 */
static ssize_t
search_highlight(struct pstate *st, char **buf, size_t *bufsz)
{
	char		 ansibuf[32]; /* current word highlight */
	char		*search_buf;
	const wchar_t	*line; /* current line */
	void		*p;
	int		 wchvis;
	size_t		 i, /* search result index */
			 j, /* line that search result appears on */
			 pos, /* wchar position in line */
			 vis, /* visible columns until "pos" in line */
			 sz, /* wchars in search string */
			 mbsz, /* multi-byte search string length */
			 vissz, /* visible length of search string */
			 linesz, /* wchar length of current line */
			 bufpos = 0, /* position in output buffer */
			 ansisz; /* size of current word highlight */
	wchar_t		 term; /* ANSI escape terminator */

	if (st->search_ressz == 0)
		return 0;

	/* NUL terminate at outset.  (Happens on resize as well.) */

	if (*bufsz > 0)
		(*buf)[0] = '\0';

	/* Get byte length and visible columns of search. */

	assert(st->search_buf_wc != NULL);
	if ((mbsz = wcstombs(NULL, st->search_buf_wc, 0)) == (size_t)-1)
		return -1;
	if ((search_buf = malloc(mbsz + 1)) == NULL)
		return -1;
	wcstombs(search_buf, st->search_buf_wc, mbsz + 1);
	vissz = wcswidth(st->search_buf_wc, SIZE_MAX);
	sz = wcslen(st->search_buf_wc);

	for (i = 0; i < st->search_ressz; i++) {
		j = st->search_res[i];
		line = st->wlines[j];
		linesz = wcslen(line);
		
		/* Ignore if before current, stop if after window. */

		if (j < st->linepos)
			continue;
		if (j >= st->linepos + st->wheight - 1)
			break;

		/*
		 * Step through line looking for matches.
		 * Carefully count up visible characters, because the
		 * ANSI positional escape will use those, not bytes.
		 */

		for (vis = pos = 0; pos <= linesz - sz; ) {
			/*
			 * Invisible ANSI escape: skip to the end.
			 * The "end" is defined as to whether this is
			 * CSI or OSC.  For CSI, we only accept "m"
			 * termination.  For OSC, backslash.
			 * If neither, skip the opener.
			 */

			if (line[pos] == L'\e' &&
			    pos + 1 <= linesz - sz) {
				term = line[pos + 1] == '[' ? L'm' :
				    line[pos + 1] == ']' ? L'\\' :
				    L'\0';
				if (term == L'\0') {
					pos++;
					continue;
				}
				pos++;
				while (line[pos] != L'\0' &&
				    line[pos] != term)
					pos++;
				if (line[pos] == L'\0')
					break;
				pos++;
				continue;
			} else if (line[pos] == L'\e') {
				pos++;
				continue;
			}

			/*
			 * The meat of this whole function: check
			 * whether the current word at the current
			 * position matches the search string.  If it
			 * doesn't, advance and continue.
			 */

			if (wcsncmp(&line[pos], st->search_buf_wc,
			    sz) != 0) {
				if ((wchvis = wcwidth(line[pos])) > 0)
					vis += wchvis;
				pos++;
				continue;
			}

			/*
			 * ANSI buffer to jump to row/column (both
			 * starting at 1) and then reverse highlight.
			 */

			ansisz = snprintf(ansibuf, sizeof(ansibuf),
			    "\e[%zu;%zuH\e[7m",
			    (j - (st->linepos - st->topmargin)) + 1,
			    vis + 1);

			/* Allocate buffer space and concatenate. */

			if (bufpos + ansisz + mbsz + 4 + 1 > *bufsz) {
				*bufsz = bufpos + ansisz + mbsz + 4 + 1;
				if ((p = realloc(*buf, *bufsz)) == NULL)
					return -1;
				*buf = p;
				(*buf)[bufpos] = '\0';
			}

			strlcat(*buf, ansibuf, *bufsz);
			strlcat(*buf, search_buf, *bufsz);
			strlcat(*buf, "\e[0m", *bufsz);

			bufpos += ansisz + mbsz + 4;
			pos += sz;
			vis += vissz;
			continue;
		}
	}

	free(search_buf);

	/*
	 * Save and restore position on screen, otherwise the buffer
	 * will leave the cursor after the last position.
	 */

	if (bufpos > 0) {
		if (bufpos + 7 > *bufsz) {
			*bufsz = bufpos + 7;
			if ((p = realloc(*buf, *bufsz)) == NULL)
				return -1;
			*buf = p;
		}
		memmove(&(*buf)[3], *buf, bufpos);
		memcpy(*buf, "\e[s", 3);
		memcpy(&(*buf)[bufpos] + 3, "\e[u", 3);
		(*buf)[bufpos + 6] = '\0';
		bufpos += 6;
	}

	return (ssize_t)bufpos;
}

/*
 * The input buffer consists of zero or more stateless queries.  (Zero
 * if there's a partial stateless query.)  Process a single one and
 * return its response code.
 */
static enum pstate_res
input_stateless(struct pstate *st, size_t *pos)
{
	assert(*pos < st->bufpos);
	switch (st->buf[*pos]) {
	case L'R': /* redraw */
		return PSTATE_REDRAW;
	case L'q': /* quit */
		return PSTATE_EXIT;
	case L'Q': /* quit raw */
		return PSTATE_EXIT_RAW;
	case L'h': /* quit raw */
		free(st->usermessage);
		st->usermessage = strdup("see mandoc-pager(7) for help");
		return PSTATE_REDRAW_STATE;
	case L'\006': /* down page */
	case L'f':
	case L' ':
		return input_down(st, st->wheight - 1);
	case L'\002': /* up page */
	case L'b':
		return input_up(st, st->wheight - 1);
	case L'G': /* end of file */
		return input_down(st, st->linesz);
	case L'g': /* beginning of file */
		return input_up(st, st->linesz);
	case L'e': /* down line */
	case L'j':
	case L'\n':
		return input_down(st, 1);
	case L'k': /* up line */
		return input_up(st, 1);
	case L'\004': /* down half page */
	case L'd':
		return input_down(st, st->custom_jump ?
		    st->custom_jump : st->wheight / 2);
	case L'\025': /* up half page */
	case L'u':
		return input_up(st, st->custom_jump ?
		    st->custom_jump : st->wheight / 2);
	case L'n': /* next search location after current */
		return !st->search_rev ? 
		    search_next(st) : search_previous(st);
	case L'N': /* previous search location after current */
		return st->search_rev ? 
		    search_next(st) : search_previous(st);
	case L'\033':
		if (*pos + 1 >= st->bufpos)
			return PSTATE_MORE;
		(*pos)++;
		switch (st->buf[*pos]) {
		case L'[':
			if (*pos + 1 >= st->bufpos)
				return PSTATE_MORE;
			(*pos)++;
			switch (st->buf[*pos]) {
			case L'B': /* down line (arrow key) */
				return input_down(st, 1);
			case L'A': /* up line (arrow key) */
				return input_up(st, 1);
			case L'H': /* beginning of file (home key) */
				return input_up(st, st->linesz);
			case L'F': /* end of file (end key) */
				return input_down(st, st->linesz);
			case L'6':
				if (*pos + 1 >= st->bufpos)
					return PSTATE_MORE;
				(*pos)++;
				switch (st->buf[*pos]) {
				case L'~': /* down page (page-down) */
					return input_down(st,
					    st->wheight - 1);
				default:
					break;
				}
				break;
			case L'5':
				if (*pos + 1 >= st->bufpos)
					return PSTATE_MORE;
				(*pos)++;
				switch (st->buf[*pos]) {
				case L'~': /* up page (page-up) */
					return input_up(st,
					    st->wheight - 1);
				default:
					break;
				}
				break;
			}
			break;
		default:
			break;
		}
		break;
	default:
		break;
	}

	return PSTATE_CONTINUE;
}

/*
 * Accumulate characters to search for, possibly kicking off the search
 * itself (and aligning on the next/previous search result).
 */
static enum pstate_res
input_stateful_search(struct pstate *st)
{
	size_t	 	 i;
	enum pstate_res	 res;

	assert (st->buf[0] == L'?' || st->buf[0] == L'/');

	/* Nothing to search for yet... */

	if (st->bufpos == 1)
		return PSTATE_REDRAW_STATE;

	/* Toggle forward/backward every time. */

	st->search_rev = st->buf[0] == L'?';

	for (i = 1; i < st->bufpos; i++) {
		switch (st->buf[i]) {
		case L'\n':
			/*
			 * End of search query.  Copy over search
			 * buffer, generate results, and kick to the
			 * next result (if found).
			 */

			search_free(st);
			st->buf[i] = L'\0';
			st->search_buf_wc = wcsdup(st->buf + 1);
			if (st->search_buf_wc == NULL)
				return PSTATE_ERROR;

			/* Search for results... */

			res = search_text(st);
			if (st->search_ressz > 0)
				return input_buf_reset(st,
				    i + 1,
				    st->search_rev ?
				    search_previous(st) :
				    search_next(st));

			/*
			 * Result is either a redraw code (clear buffer
			 * and return) or return immediately.
			 */

			if (res != PSTATE_REDRAW_STATE &&
			    res != PSTATE_REDRAW)
				return res;

			return input_buf_reset(st, i + 1, res);
		case L'\025': /* erase line */
			return input_buf_shift(st, i + 1, i,
			    PSTATE_REDRAW_STATE);
		case L'\b': /* remove from buffer */
		case 127:
			return input_buf_shift(st, i + 1, 2,
			    PSTATE_REDRAW_STATE);
		default:
			break;
		}
	}

	/* Continue accumulating characters to search for... */

	return PSTATE_REDRAW_STATE;
}

/*
 * Accumulate digits for a ranged query (like 20 down), possibly kicking
 * off the navigation and aligning on the next position.  If the number
 * is too large, it's silently truncated to zero.
 */
static enum pstate_res
input_stateful_ranged(struct pstate *st)
{
	size_t		 sz, i;
	wchar_t		*ep;
	unsigned long	 ulval;

	assert(iswdigit((wint_t)st->buf[0]));

	/*
	 * A COUNT number prior to some of the anvigation commands will
	 * use those to override the default amount to move.
	 */

	if (st->bufpos == 1 ||
	    iswdigit((wint_t)st->buf[st->bufpos - 1]))
		return PSTATE_REDRAW_STATE;
	
	/*
	 * Format the count w/o the command.
	 * Let overly-large numbers just saturate.
	 */

	ulval = wcstoul(st->buf, &ep, 10);
	sz = (errno == ERANGE && ulval == ULONG_MAX) ?
		SIZE_MAX : (size_t)ulval;
	assert(*ep != L'\0');
	assert(ep > st->buf);
	i = (size_t)(ep - st->buf);

	/* Process the command. */

	switch (st->buf[i]) {
	case L'\b': /* remove from buffer */
	case 127:
		return input_buf_shift(st, i + 1, 2,
		    PSTATE_REDRAW_STATE);
	case L'\004': /* scroll down */
	case L'd':
		if (sz == 0 && st->custom_jump == 0)
			sz = st->wheight / 2;
		else if (sz == 0)
			sz = st->custom_jump;
		else
			st->custom_jump = sz;
		/* FALLTHROUGH */
	case L' ': /* scroll down */
	case L'\n':
	case L'e':
	case L'\006':
	case L'f':
	case L'j':
		return input_buf_reset(st, i + 1,
		    input_down(st, sz == 0 ? 1 : sz));
	case L'u':
		if (sz == 0 && st->custom_jump == 0)
			sz = st->wheight / 2;
		else if (sz == 0)
			sz = st->custom_jump;
		else
			st->custom_jump = sz;
		/* FALLTHROUGH */
	case L'\002':
	case L'b':
	case L'k':
		return input_buf_reset(st, i + 1,
		    input_up(st, sz == 0 ? 1 : sz));
	case L'G': /* go to specific index */
	case L'g':
		st->linepos = sz < 2 ? 0 : sz - 1;
		return input_buf_reset(st, i + 1, PSTATE_REDRAW);
	case L'\033':
		if (i + 2 > st->bufpos)
			return PSTATE_MORE;
		switch (st->buf[i + 1]) {
		case L'[':
			if (i + 3 > st->bufpos)
				return PSTATE_MORE;
			switch (st->buf[i + 2]) {
			case L'B': /* page down */
				return input_buf_reset(st,
				    i + 3, input_down(st, sz));
			case L'A': /* page up */
				return input_buf_reset(st,
				    i + 3, input_up(st, sz));
			default:
				break;
			}
			break;
		default:
			break;
		}
		break;
	default:
		break;
	}

	return input_buf_reset(st, i + 1, PSTATE_REDRAW_STATE);
}

/*
 * The input buffer consists of a stateful query, possibly followed by
 * other queries. Pass along to the particular stateful type.
 */
static enum pstate_res
input_stateful(struct pstate *st)
{
	assert(st->buf[0] == L'?' || st->buf[0] == L'/' ||
	    iswdigit((wint_t)st->buf[0]));

	if (st->buf[0] == L'?' || st->buf[0] == L'/')
		return input_stateful_search(st);

	return input_stateful_ranged(st);
}

/*
 * Reentrantly process input.  Return a state code to indicate to the
 * caller what to do.  This can read multiple input commands at a time
 * (if, e.g., the terminal serialises a page up and page down at the
 * same time).
 */
static enum pstate_res
input(struct pstate *st)
{
	char		 buf[32]; /* read buffer */
	size_t		 i,
			 mbsz; /* wide-character elements stored */
	enum pstate_res	 res, /* stateless result (accumulative) */
			 nres; /* temporary result */
	ssize_t		 ssz; /* size read from stdin */
	void		*p; /* for reallocating */

	/* Read a fixed buffer and copy into the command buffer. */

	if ((ssz = read(STDIN_FILENO, buf, sizeof(buf))) < 0) {
		if (errno == EAGAIN)
			return PSTATE_SUSPEND;
		return PSTATE_ERROR;
	} else if (ssz == 0)
		return PSTATE_CONTINUE;

	/*
	 * Stash the buffer into a NUL-terminated  multi-byte buffer
	 * array, then convert into wide character.  If the multi-byte
	 * array doesn't convert (in-sequence), then keep reading.
	 */

	if (st->rawbufpos + ssz + 1 > st->rawbufsz) {
		st->rawbufsz = st->rawbufpos + ssz + 1;
		if ((p = realloc(st->rawbuf, st->rawbufsz)) == NULL)
			return PSTATE_ERROR;
		st->rawbuf = p;
	}
	memcpy(&st->rawbuf[st->rawbufpos], buf, ssz);
	st->rawbufpos += ssz;
	st->rawbuf[st->rawbufpos] = '\0';

	if (st->bufpos + st->rawbufpos > st->bufsz) {
		st->bufsz = st->bufpos + st->rawbufpos;
		p = reallocarray(st->buf, st->bufsz, sizeof(wchar_t));
		if (p == NULL)
			return PSTATE_ERROR;
		st->buf = p;
	}
	mbsz = mbstowcs(&st->buf[st->bufpos], st->rawbuf,
	    st->bufsz - st->bufpos);
	if (mbsz == (size_t)-1)
		return PSTATE_MORE;

	/* Success: the buffer is now wide-character clean. */

	st->rawbufpos = 0;
	st->bufpos += mbsz;

	/* Clear any existing search result messages. */

	free(st->usermessage);
	st->usermessage = NULL;
	
	/*
	 * Clear stateless messages out of the buffer, if they appear
	 * there.  "Stateless" means that they're just single commands.
	 * Accumulate responses unless severe (exit or error).
	 */

	res = PSTATE_CONTINUE;
	for (i = 0; i < st->bufpos; i++) {
		if (st->buf[i] == L'?' || st->buf[0] == L'/' ||
		    iswdigit((wint_t)st->buf[i]))
			break;
		switch ((nres = input_stateless(st, &i))) {
		case PSTATE_SUSPEND:
		case PSTATE_MORE:
		case PSTATE_ERROR:
		case PSTATE_EXIT:
		case PSTATE_EXIT_RAW:
			/* Exit immediately. */
			return nres;
		case PSTATE_CONTINUE:
			/* Don't modify redraw state. */
			break;
		case PSTATE_REDRAW:
			/* Unconditionally upgrade redraw state. */
			res = nres;
			break;
		case PSTATE_REDRAW_STATE:
			/* Conditionally upgrade redraw state. */
			if (res == PSTATE_CONTINUE)
				res = nres;
			break;
		}
	}

	/*
	 * Check if there's nothing more.
	 * Otherwise, move on to stateful messages...
	 */

	input_buf_reset(st, i, res);
	return st->bufpos == 0 ? res : input_stateful(st);
}

/*
 * Disable raw mode.
 */
static void
disable_raw_mode(struct pstate *st)
{
	(void)tcsetattr(STDIN_FILENO, TCSANOW, &st->termios_input);
}

/*
 * Enable raw mode to get character by character.
 */
static void
enable_raw_mode(struct pstate *st)
{
	struct termios raw;

	(void)tcgetattr(STDIN_FILENO, &st->termios_input);
	raw = st->termios_input;
	raw.c_lflag &= ~(ICANON | ECHO);
	(void)tcsetattr(STDIN_FILENO, TCSANOW, &raw);

}

static void
handle_signal(int sig)
{
	if (sig == SIGWINCH)
		sigwinch = 1;
	else if (sig == SIGTSTP)
		sigstop = 1;
	else
		sigterm = 1;
}

/*
 * The usual "check if a string in a binary buffer equals the given
 * string" dance.  Return zero on no-match, non-zero on match.
 */
static int
format_eq(const wchar_t **cp, size_t *sz, const wchar_t *match,
    size_t msz)
{
	if (*sz < msz || wcsncmp(*cp, match, msz) != 0)
		return 0;
	*cp += msz;
	*sz -= msz;
	return 1;
}

/*
 * Grow the format string buffer (only embiggenifying it, never
 * shrinking), returning zero on failure, non-zero on success.
 */
static int
format_grow(char **status, size_t statuspos, size_t grow,
    size_t *statussz)
{
	void	*p;

	if (statuspos + grow > *statussz) {
		if ((p = realloc(*status, statuspos + grow)) == NULL)
			return 0;
		*statussz = statuspos + grow;
		*status = p;
	}
	return 1;
}

/*
 * Like format_putchar, but for wide characters.
 */
static void
format_putwchar(struct pstate *st, char **status, size_t *statussz,
    size_t *statuspos, size_t *visible, wchar_t c)
{
	char	 nbuf[MB_CUR_MAX];
	size_t	 nwidth;
	int	 sz;

	if ((nwidth = wcwidth(c)) == (size_t)-1)
		return;
	if ((sz = wctomb(nbuf, c)) <= 0)
		return;
	if (*visible + nwidth >= st->wwidth)
		return;
	if (!format_grow(status, *statuspos, sz + 1, statussz))
		return;
	memcpy(&(*status)[*statuspos], nbuf, sz);
	*statuspos += sz;
	(*status)[*statuspos] = '\0';
	(*visible) += nwidth;
}

/*
 * Like format_puts, but for wide characters.
 */
static void
format_putws(struct pstate *st, char **status, size_t *statussz,
    size_t *statuspos, size_t *visible, const wchar_t *cp)
{
	size_t	 sz, width;

	sz = wcslen(cp);
	width = wcswidth(cp, sz);

	if (*visible + width >= st->wwidth)
		return;
	if (!format_grow(status, *statuspos, sz + 1, statussz))
		return;

	wcstombs(&(*status)[*statuspos], cp, sz);
	(*status)[*statuspos + sz] = '\0';
	(*statuspos) += sz;
	(*visible) += sz;
}

/*
 * Put a string into the format string buffer.  Does nothing on failure.
 */
static void
format_puts(struct pstate *st, char **status, size_t *statussz,
    size_t *statuspos, size_t *visible, const char *cp)
{
	size_t	 sz;

	sz = strlen(cp);
	if (*visible + sz >= st->wwidth)
		return;
	if (!format_grow(status, *statuspos, sz + 1, statussz))
		return;
	memcpy(&(*status)[*statuspos], cp, sz);
	(*status)[*statuspos + sz] = '\0';
	(*statuspos) += sz;
	(*visible) += sz;
}

/*
 * Put a single character into the format string buffer.  Does nothing
 * on failure.
 */
static void
format_putchar(struct pstate *st, char **status, size_t *statussz,
    size_t *statuspos, size_t *visible, char c)
{
	if (visible != NULL && *visible + 1 >= st->wwidth)
		return;
	if (!format_grow(status, *statuspos, 2, statussz))
		return;
	(*status)[*statuspos] = c;
	(*status)[*statuspos + 1] = '\0';
	(*statuspos)++;
	if (visible != NULL)
		(*visible)++;
}

/*
 * Format a line using built-in formatters and place it into the
 * unterminated "status" buffer. Return the number of bytes in the
 * status string.
 */
static size_t
format_line(struct pstate *st, const wchar_t *fmt, char **status,
    size_t *statussz)
{
	char		 nbuf[32]; /* buffer for number formatting */
	char		*input = NULL; /* buffer for user input */
	const wchar_t	*cp; /* position in "fmt" */
	size_t		 pos = 0, /* position in "status" */
			 vis = 0, /* visible chars in "status" */
			 inputsz = 0, /* size of "input" */
			 inputpos = 0, /* position in "input" */
			 inputvis = 0, /* visible chars in "input" */
			 inputstart, /* start position in "input" */
			 i, j,
			 spanlen, /* computed span length */
			 sz, /* bytes remaining in "cp" */
			 inputs = 0, /* number of $input */
			 spans = 0; /* number of $span */
	const struct libpager_page *page = NULL; /* current page */
	const struct libpager_section *section = NULL; /* current section */

	assert(fmt != NULL);
	cp = fmt;
	sz = wcslen(fmt);

	/*
	 * Find out what page and section we're in.  TODO: this could be
	 * faster with search bisection.
	 */

	if (st->dat.pagesz > 0) {
		for (i = 0; i < st->dat.pagesz - 1; i++)
			if (st->linepos < st->dat.pages[i + 1].line)
				break;
		page = &st->dat.pages[i];
		assert(page != NULL);
		if (page->sectionsz > 0) {
			for (i = 0; i < page->sectionsz - 1; i++) {
				if (st->linepos <
				    page->sections[i].line)
					break;
				if (st->linepos <
				    page->sections[i + 1].line) {
					section = &page->sections[i];
					break;
				}
			}
		}
	}
	
	/* Start with replacing fields with inflexible content. */

	while (*cp != L'\0') {
		assert(sz > 0);
		if (*cp != L'$') {
			/* TODO: ANSI escape. */
			format_putwchar(st, status, statussz, &pos,
			    &vis, *cp++);
			sz--;
			continue;
		}
		if (format_eq(&cp, &sz, L"$input", 6)) {
			inputs++;
			format_putchar(st, status, statussz, &pos,
			    NULL, 3);
			continue;
		} else if (format_eq(&cp, &sz, L"$usermessage", 12)) {
			if (st->usermessage == NULL)
				continue;
			format_puts(st, status, statussz, &pos,
			    &vis, st->usermessage);
			continue;
		} else if (format_eq(&cp, &sz, L"$current", 8)) {
			snprintf(nbuf, sizeof(nbuf), "%zu",
			    st->linepos + 1);
			format_puts(st, status, statussz, &pos,
			    &vis, nbuf);
			continue;
		} else if (format_eq(&cp, &sz, L"$total", 6)) {
			snprintf(nbuf, sizeof(nbuf), "%zu",
			    st->linesz);
			format_puts(st, status, statussz, &pos,
			    &vis, nbuf);
			continue;
		} else if (format_eq(&cp, &sz, L"$percent", 8)) {
			snprintf(nbuf, sizeof(nbuf), "%zu%%",
			    (size_t)((st->linepos + st->wheight) /
				    (double)st->linesz * 100.0));
			format_puts(st, status, statussz, &pos,
			    &vis, nbuf);
			continue;
		} else if (format_eq(&cp, &sz, L"$manpage-msec", 13)) {
			if (page != NULL)
				format_putws(st, status, statussz, &pos,
				    &vis, page->msec);
			continue;
		} else if (format_eq(&cp, &sz, L"$manpage-title", 14)) {
			if (page != NULL)
				format_putws(st, status, statussz, &pos,
				    &vis, page->title);
			continue;
		} else if (format_eq(&cp, &sz, L"$manpage-volume", 15)) {
			if (page != NULL)
				format_putws(st, status, statussz, &pos,
				    &vis, page->vol);
			continue;
		} else if (format_eq(&cp, &sz, L"$manpage-sec", 12)) {
			if (section != NULL)
				format_putws(st, status, statussz, &pos,
				    &vis, section->name);
			continue;
		} else if (format_eq(&cp, &sz, L"$span", 5)) {
			spans++;
			format_putchar(st, status, statussz, &pos,
			    NULL, 4);
			continue;
		}
		format_putwchar(st, status, statussz, &pos, &vis, *cp++);
	}

	/* Inputs are variable-length. */

	if (inputs > 0) {
		/*
		 * The full visible length available for each input string.
		 * Give ourselves a minimum of three columns: the
		 * prompt, a value, and an ellipsis.
		 */

		assert(vis >= inputs);
		spanlen = (vis + inputs >= st->wwidth) ? 1 :
		    (st->wwidth - (vis + inputs)) / inputs;
		if (spanlen <= 4)
			spanlen = 4;

		/*
		 * Starting at the end of the buffer, count visible
		 * spaces backward until we reach the maximum number
		 * that we can show.  For search queries, ignore the
		 * prompt value at the beginning: we'll add this in
		 * ourselves.
		 */

		inputstart = 1;
		if (st->bufpos == 0 ||
		    (st->buf[0] != L'/' && st->buf[0] != L'?'))
			inputstart = 0;

		for (j = 1, i = st->bufpos; i > inputstart; i--) {
			/* Make room for escaped escape. */
			if (st->buf[i - 1] <= L'\033')
				sz = 2;
			else
				sz = wcwidth(st->buf[i - 1]);
			/* Account for ellipis. */
			if (j + sz >= spanlen - 1)
				break;
			j += sz;
		}

		/* Start with the prompt. */

		if (st->bufpos == 0 ||
		    (st->buf[0] != L'/' && st->buf[0] != L'?'))
			format_putchar(st, &input, &inputsz,
			    &inputpos, &inputvis, ':');
		else
			format_putchar(st, &input, &inputsz,
			    &inputpos, &inputvis, st->buf[0]);

		/* If we're not showing the full buffer, ellipsis. */

		if (i > inputstart)
			format_putwchar(st, &input, &inputsz,
			    &inputpos, &inputvis, L'\u2026');

		for ( ; i < st->bufpos; i++) {
			/* Escape the escape. */
			if ((wint_t)st->buf[i] <= L'\033') {
				format_putchar(st, &input,
				    &inputsz, &inputpos,
				    &inputvis, '@' + st->buf[i]);
				format_putchar(st, &input,
				    &inputsz, &inputpos,
				    &inputvis, '^');
			} else
				format_putwchar(st, &input,
				    &inputsz, &inputpos,
				    &inputvis, st->buf[i]);
		}

		/* Splice the input into the buffer. */

		for (i = 0; inputs > 0 && i < pos; )
			if ((*status)[i] == 3) {
				format_grow(status, pos, inputpos, statussz);
				memmove(&(*status)[i + inputpos],
				    &(*status)[i + 1], pos - (i + 1));
				pos--;
				memcpy(&(*status)[i], input, inputpos);
				i += inputpos;
				pos += inputpos;
				vis += inputvis;
				inputs--;
			} else
				i++;
	}

	/*
	 * Fill in the spans: divide up the remaining space, then
	 * distribute it to each span entry.  A span should have at
	 * least one column. TODO: remainder in last span.
	 */

	if (spans > 0) {
		/*
		 * The remaining visible length available for spans.
		 * Give ourselves a minimum of one columns. 
		 */

		assert(vis >= spans);
		spanlen = (vis + spans >= st->wwidth) ? 1 :
		    ((st->wwidth + 1) - (vis + spans)) / spans;

		/* Splice the span into the buffer. */

		for (i = 0; spans > 0 && i < pos; ) {
			if ((*status)[i] == 4) {
				format_grow(status, pos, spanlen, statussz);
				memmove(&(*status)[i + spanlen],
				    &(*status)[i + 1], pos - (i + 1));
				pos--;
				for (j = 0; j < spanlen; j++)
					(*status)[i++] = ' ';
				pos += spanlen;
				vis += spanlen;
				spans--;
			} else
				i++;
		}
	}

	free(input);
	return pos;
}

/*
 * Conditionally resize the output "window" buffer, already at
 * "windowsz", to be at least "nsz", but only embiggening, never
 * ensmallening. Return zero on failure, non-zero on success.
 */
static int
window_resize(char **window, size_t *windowsz, size_t nsz)
{
	void	 *p;

	if (nsz <= *windowsz)
		return 1;
	if ((p = realloc(*window, nsz)) == NULL)
		return 0;
	*window = p;
	*windowsz = nsz;
	return 1;
}

/*
 * Free and clear private data.
 */
static void
dat_free(struct pstate_dat *dat)
{
	size_t	 i, j;

	for (i = 0; i < dat->pagesz; i++) {
		for (j = 0; j < dat->pages[i].sectionsz; j++)
			free(dat->pages[i].sections[j].name);
		free(dat->pages[i].title);
		free(dat->pages[i].msec);
		free(dat->pages[i].vol);
		free(dat->pages[i].sections);
	}
	free(dat->pages);
	dat->pages = NULL;
	dat->pagesz = 0;
}

/*
 * Copy data from the libpager_update into the pstate_dat structure.
 * Returns zero on failure, non-zero on success.
 */
static int
dat_copy(struct pstate_dat *dat, const struct libpager_update *req,
    size_t offs)
{
	size_t	 i, j;

	dat_free(dat);

	if (req->pagesz == 0)
		return 1;
	dat->pages = calloc(req->pagesz, sizeof(struct libpager_page));
	if (dat->pages == NULL)
		return 0;
	dat->pagesz = req->pagesz;
	for (i = 0; i < req->pagesz; i++) {
		if (req->pages[i].meta != NULL) {
			if (!mbs2wcs(&dat->pages[i].msec,
			    req->pages[i].meta->msec))
				return 0;
			if (!mbs2wcs(&dat->pages[i].vol,
			    req->pages[i].meta->vol))
				return 0;
			if (!mbs2wcs(&dat->pages[i].title,
			    req->pages[i].meta->title))
				return 0;
		}
		dat->pages[i].line = req->pages[i].line > offs ?
		    req->pages[i].line - offs : 0;
		if (req->pages[i].sectionsz == 0)
			continue;
		dat->pages[i].sections = calloc(req->pages[i].sectionsz,
		    sizeof(struct libpager_section));
		if (dat->pages[i].sections == NULL)
			return 0;
		dat->pages[i].sectionsz = req->pages[i].sectionsz;
		for (j = 0; j < req->pages[i].sectionsz; j++) {
			dat->pages[i].sections[j].line =
			    req->pages[i].sections[j].line > offs ?
			    req->pages[i].sections[j].line - offs : 0;
			if (!mbs2wcs(&dat->pages[i].sections[j].name,
			    req->pages[i].sections[j].name))
				return 0;
		}
	}

	return 1;
}

/*
 * Read the formatted content, convert to wide-character, and parse out
 * lines.  The wide-character format is used throughout the pager to
 * determine (e.g.) column offsets, while the given multibyte format is
 * used when serialising directly into the window.  Returns zero on
 * failure, non-zero on success.
 */
static int
request_content(const struct libpager *pager, struct pstate *st)
{
	struct libpager_update	 req; /* update request */
	void			*p;
	char			*cp;
	size_t			 i, j,
				 offs = 0, /* marginalia offset */
				 wdatasz; /* st->wdata length */
	int			 rc = 0; /* return code */

	memset(&req, 0, sizeof(struct libpager_update));
	req.width = st->width;
	if (pager->process(pager->arg, &req) == -1)
		goto out;

	/*
	 * To begin with, the buffer must be eoln terminated.
	 * Strip the trailing newlines, leaving at least one NUL.
	 * Then optionally strip the marginalia.
	 * This must be done BEFORE dat_copy, because we must offset the
	 * line numbers given by the new line numbers.
	 */

	if (req.contentsz == 0 ||
	    req.content[req.contentsz - 1] != '\n')
		goto out;
	while (req.contentsz > 0 &&
	    req.content[req.contentsz - 1] == '\n')
		req.content[--req.contentsz] = '\0';
	if (req.contentsz == 0)
		goto out;

	/* Optionally strip out marginalia. */

	if (pager->nomarginalia) {
		/*
		 * Top margin and subsequent (blank) newlines.
		 */
		cp = memchr(req.content, '\n', req.contentsz);
		if (cp != NULL) {
			req.contentsz -= (cp - req.content) + 1;
			req.content = cp + 1;
			offs = 1;
		}
		while (req.contentsz > 0 && req.content[0] == '\n') {
			req.content++;
			req.contentsz--;
			offs++;
		}
		/*
		 * Bottom margin and previous (blank) newlines.
		 */
		cp = memrchr(req.content, '\n', req.contentsz);
		if (cp != NULL) {
			req.contentsz = cp - req.content;
			req.content[req.contentsz] = '\0';
		}
		while (req.contentsz > 0 &&
		    req.content[req.contentsz - 1] == '\n')
			req.content[--req.contentsz] = '\0';
		if (req.contentsz == 0)
			goto out;
	}

	st->data = req.content;
	st->enddata = &st->data[req.contentsz];

	/* Copy our private data, offsetting any line numbers. */

	if (!dat_copy(&st->dat, &req, offs))
		goto out;

	/*
	 * Convert into char.  The wide-character buffer is guaranteed
	 * to be NUL terminated.
	 */

	if ((wdatasz = mbstowcs(NULL, st->data, 0)) == (size_t)-1)
		goto out;
	/* Make room for NUL... */
	if (wdatasz + 1 > st->wdatamaxsz) {
		st->wdatamaxsz = wdatasz + 1;
		p = reallocarray(st->wdata, st->wdatamaxsz,
		    sizeof(wchar_t));
		if (p == NULL)
			goto out;
		st->wdata = p;
	}
	if (mbstowcs(st->wdata, st->data, wdatasz) == (size_t)-1)
		goto out;
	st->wdata[wdatasz] = L'\0';

	/*
	 * Assign into lines.  The "lines" pointers are directly into
	 * the unmodified source, while "wlines" are NUL terminated.
	 */

	for (st->linesz = 1, i = 0; i < req.contentsz; i++)
		if (st->data[i] == '\n')
			st->linesz++;
	p = reallocarray(st->lines, st->linesz, sizeof(char *));
	if (p == NULL)
		goto out;
	st->lines = p;
	p = reallocarray(st->wlines, st->linesz, sizeof(wchar_t *));
	if (p == NULL)
		goto out;
	st->wlines = p;
	st->lines[0] = st->data;
	for (i = 0, j = 1; i < req.contentsz; i++) {
		if (st->data[i] != '\n')
			continue;
		assert(j < st->linesz);
		st->lines[j++] = &st->data[i + 1];
	}

	/* NUL-terminate wlines. */

	st->wlines[0] = st->wdata;
	for (i = 0, j = 1; i < wdatasz; i++) {
		if (st->wdata[i] != L'\n')
			continue;
		assert(j < st->linesz);
		st->wdata[i] = L'\0';
		st->wlines[j++] = &st->wdata[i + 1];
	}

	rc = 1;
out:
	terminal_free_pages(req.pages, req.pagesz);
	return rc;
}

/*
 * Suspend the current pager with SIGSTOP after setting up our terminal
 * for normal operation, then re-enter pager mode after.  Returns zero
 * on failure, non-zero on success.
 */
static int
suspend(struct pstate *st)
{
	if (write(STDOUT_FILENO, "\033[?1049l\033[?7h\033[?25h", 19) == -1)
		return 0;
	disable_raw_mode(st);
	if (raise(SIGSTOP) == -1)
		return 0;
	enable_raw_mode(st);
	if (write(STDOUT_FILENO, "\033[?7l\033[?25l\033[?1049h", 19) == -1)
		return 0;
	return 1;
}

/*
 * Compute the window dimensions.  This closely mirrors the logic in
 * term_ascii.c, but is intentionally replicated here to keep the pager
 * distinct from the main mandoc sources.
 */
static void
libpager_window(const struct libpager *pager, struct pstate *st)
{
	size_t	 max_visible = 78;

	st->wheight = st->height - st->topmargin;
	st->wwidth = max_visible;

 	if (pager->width_fixed) {
 		st->wwidth = pager->width_fixed;
 		if (st->width &&
 		    st->wwidth > st->width) 
 			st->wwidth = st->width;
 	} else if (pager->width_min || pager->width_max) {
 		if (st->width)
 			max_visible = st->width;
 		st->wwidth = max_visible * pager->width_percent;
 		if (pager->width_min &&
 		    st->wwidth < pager->width_min)
 			st->wwidth = pager->width_min;
 		if (pager->width_max &&
 		    st->wwidth > pager->width_max)
 			st->wwidth = pager->width_max;
 	}
}

static int
libpager_run_internal(const struct libpager *pager)
{
	char		 *headbuf = NULL, /* header status bar */
			 *footbuf = NULL; /* footer status bar */
	struct pstate	  st; /* state of pager */
	struct winsize	  ws; /* ioctl(TIOCGWINSZ) */
	struct sigaction  sa; /* signal setting */
	fd_set		  fds; /* pselect for STDIN_FILENO */
	sigset_t	  bmask, /* blocked mask */
			  mask; /* unblocked mask */
	char		 *window = NULL; /* window buffer */
	char		 *highlight = NULL;
	ssize_t		  ssz;
	size_t		  sz, nsz,
			  oldwidth = 0, /* width in last draw */
			  oldheight = 0, /* heigth in last draw */
			  windowsz = 0, /* byte size of window */
			  highlightsz = 0,
			  curheight, /* rows to draw */
			  headbufsz = 0, /* header buffer bytes */
			  footbufsz = 0; /* footer buffer bytes */
	int		  rc = 0, /* function return */
			  redraw = 2; /* 0 no, 1 status, 2 full */

	sigwinch = sigterm = sigstop = 0;
	
	memset(&st, 0, sizeof(struct pstate));

	/*
	 * Set up our signal handlers.
	 * We want to block all relevant signals (SIGINT, SIGTERM,
	 * SIGQUIT, SIGWINCH) until in a pselect() in user input.
	 */

	memset(&sa, 0, sizeof(struct sigaction));
	sa.sa_handler = handle_signal;
	sigemptyset(&sa.sa_mask);

	sigaction(SIGWINCH, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sigaction(SIGTSTP, &sa, NULL);

	sigemptyset(&bmask);
	sigaddset(&bmask, SIGWINCH);
	sigaddset(&bmask, SIGINT);
	sigaddset(&bmask, SIGTERM);
	sigaddset(&bmask, SIGQUIT);
	sigaddset(&bmask, SIGTSTP);

	sigprocmask(SIG_BLOCK, &bmask, &mask);
	st.topmargin = pager->header != NULL;

	/*
	 * Prime everything with the window size.
	 * Then create the backing buffer for the window.
	 * We'll use the backing buffer for containing all of the data.
	 */

	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1)
		goto out_init;
	st.width = ws.ws_col;
	st.height = ws.ws_row;
	st.wheight = st.height - st.topmargin;
	libpager_window(pager, &st);

	/*
	 * Enter the alternate buffer and start looping on user input
	 * until told to exit.
	 */

	if (write(STDOUT_FILENO, "\033[?7l\033[?25l", 11) == -1)
		goto out_init;
	enable_raw_mode(&st);
	if (write(STDOUT_FILENO, "\033[?1049h", 8) == -1)
		goto out_raw;

	/* Raw mode for one-character-at-a-time. */

	for (;;) {
		if (redraw) {
			/*
			 * If the dimensions of the terminal have
			 * changed (or just been initialised), redraw
			 * everything.
			 */

			if (oldwidth != st.width ||
			    oldheight != st.height)
				redraw = 2;

			/*
			 * If the width has changed, reflow content and
			 * update search locations.  FIXME: this can be
			 * optimised if the window size has grown and
			 * we're at the maximum of displayed columns.
			 */

			if (oldwidth != st.width &&
			    (!request_content(pager, &st) ||
			     search_text(&st) == PSTATE_ERROR))
				goto err;

			oldwidth = st.width;
			oldheight = st.height;

			/*
			 * If the page doesn't fit within the window
			 * height-wise, only show the available lines.
			 * Otherwise, show everything.
			 */

			if (st.linesz < st.wheight) {
				st.linepos = 0;
				curheight = st.linesz;
			} else if (st.linepos + st.wheight > st.linesz) {
				st.linepos = (st.linesz + 1) -
				    st.wheight;
				curheight = st.linesz + 1;
			} else
				curheight = st.linepos + st.wheight;

			/*
			 * Avoid drawing the full buffer as much as
			 * possible because it's expensive.
			 */

			if (redraw == 2) {
				/*
				 * Create the window buffer.  Begin by
				 * the escapes to reposition and clear
				 * the window.
				 */

				nsz = 8;
				window_resize(&window, &windowsz, nsz);
				memcpy(window, "\033[H\033[0J", nsz);

				/* Write header prompt here. */

				if (pager->header != NULL) {
					sz = format_line(&st,
					    pager->header,
					    &headbuf, &headbufsz);
					window_resize(&window, &windowsz,
					    nsz + sz + 1);
					memcpy(window + nsz, headbuf,
					    sz);
					nsz += sz;
					memcpy(window + nsz, "\n", 1);
					nsz++;
				}

				/*
				 * TODO: clipping and recovering clipped
				 * text.  I originally wanted to copy in
				 * each line, with the left-shift ANSI
				 * escape beforehand, to left-shift then
				 * clip.  However, the terminal clips,
				 * then left-ships.  No good.  In order
				 * to recover clipped text, the only
				 * thing to do is manually step through
				 * each line and count visible
				 * characters that way.  PITA.
				 *
				 * Until then, directly copy in the
				 * lines from the window to display.
				 */

				sz = curheight > st.linesz ?
					(st.enddata -
					 st.lines[st.linepos]) : 
					(st.lines[curheight - 1] -
					 st.lines[st.linepos]) - 1;
				window_resize(&window, &windowsz,
				    nsz + sz + 1);
				memcpy(window + nsz,
				    st.lines[st.linepos], sz);
				nsz += sz;
				memcpy(window + nsz, "\n", 1);
				nsz++;

				/* Write prompt. */

				sz = format_line(&st, pager->footer,
				    &footbuf, &footbufsz);
				window_resize(&window, &windowsz,
				    nsz + sz);
				memcpy(window + nsz, footbuf, sz);
				nsz += sz;

				ssz = search_highlight(&st, &highlight,
				    &highlightsz);
				if (ssz < 0)
					goto err;
				sz = (size_t)ssz;
				if (sz > 0) {
					window_resize(&window,
					    &windowsz, nsz + sz);
					memcpy(window + nsz, highlight,
					    sz);
					nsz += sz;
				}
			} else {
				nsz = 5;
				/* TODO: header as well */
				window_resize(&window, &windowsz, nsz);
				memcpy(window, "\033[2K\r", nsz);
				sz = format_line(&st, pager->footer,
				    &footbuf, &footbufsz);
				memcpy(window + nsz, footbuf, sz);
				nsz += sz;
			}

			/* Write to the output. */

			if (write(STDOUT_FILENO, window, nsz) == -1)
				goto err;

			/* Reset redraw status! */

			redraw = 0;
		}

		/*
		 * Wait for data or a signal.
		 * If we received a SIGWINCH, trigger a reflow and
		 * continue processing.  Otherwise, halt.
		 */

		FD_ZERO(&fds);
		FD_SET(STDIN_FILENO, &fds);

		if (pselect(1, &fds, NULL, NULL, NULL, &mask) == -1) {
			if (errno != EINTR)
				goto err;
			if (sigterm)
				goto out;
			if (sigstop) {
				if (!suspend(&st))
					goto err;
				redraw = 2;
				sigterm = sigwinch = sigstop = 0;
				continue;
			}
			if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != -1) {
				st.width = ws.ws_col;
				st.height = ws.ws_row;
				st.wheight = st.height - st.topmargin;
				libpager_window(pager, &st);
			}
			sigterm = sigwinch = sigstop = 0;
			redraw = 2;
			continue;
		} 

		switch (input(&st)) {
		case PSTATE_SUSPEND:
			if (!suspend(&st))
				goto err;
			redraw = 2;
			break;
		case PSTATE_ERROR:
			goto err;
		case PSTATE_EXIT:
			goto out;
		case PSTATE_EXIT_RAW:
			/*
			 * When exiting "raw" (keep what's on the screen),
			 * output a newline so the footer doesn't abut the
			 * terminal prompt.
			 */
			(void)write(STDOUT_FILENO, "\n", 1);
			rc = 1;
			goto out_raw;
		case PSTATE_REDRAW:
			redraw = 2;
			break;
		case PSTATE_REDRAW_STATE:
			redraw = 1;
			break;
		case PSTATE_CONTINUE:
		case PSTATE_MORE:
			break;
		}

		/*
		 * FIXME: test if we have input with a quick poll and
		 * zero timeout, and loop if so instead of redrawing
		 * everything.
		 */
	}

out: /* Jump here for full cleanup. */
	rc = 1;

err: /* Jump here on error. */
	(void)write(STDOUT_FILENO, "\033[?1049l", 8);

out_raw: /* Jump here if not resetting the alternate buffer. */
	(void)write(STDOUT_FILENO, "\033[?7h\033[?25h", 11);
	disable_raw_mode(&st);

out_init: /* Jump here if the terminal state was not changed. */

	free(st.wdata);
	free(st.lines);
	free(st.wlines);
	free(st.buf);
	free(st.rawbuf);
	dat_free(&st.dat);
	search_free(&st);
	search_res_free(&st);
	free(st.usermessage);
	free(highlight);
	free(headbuf);
	free(footbuf);
	free(window);
	sigprocmask(SIG_SETMASK, &mask, NULL);
	return rc;
}

/*
 * This will fully run the pager sequence in a captured terminal
 * context, doing its best to restore on things like SIGTSTP and so on.
 * See mandoc-libpager(3) for details.  It will routinely call "process"
 * with "arg" to update its content with new widths.  Returns non-zero
 * on success, zero on fatal (system) error.
 *
 * NB: this is split
 * from libpager_run_internal() because I want to re-use the pager for
 * other systems, and this makes that a little easier.
 */
int
libpager_run(void *arg, libpager_process process,
    const struct manoutput *conf)
{
	struct libpager	 pager;
	const char	*footer;
	int		 rc = 0;

	memset(&pager, 0, sizeof(struct libpager));

	pager.arg = arg;
	pager.width_fixed = conf->width_fixed;
	pager.width_percent = conf->width_percent;
	pager.width_max = conf->width_max;
	pager.width_min = conf->width_min;
	pager.process = process;
	pager.nomarginalia = conf->pagernomarginalia;

	/*
	 * Convert header and footer to wide character.
	 * Use a default value for the footer, if not given.
	 */

	if (!mbs2wcs(&pager.header, conf->pagerhead))
		goto out;
	if ((footer = conf->pagerfoot) == NULL)
		footer = "$input $usermessage";
	if (!mbs2wcs(&pager.footer, footer))
		goto out;

	rc = libpager_run_internal(&pager);
out:
	free(pager.header);
	free(pager.footer);
	return rc;
}
