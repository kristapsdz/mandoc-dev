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
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>

#include "libpager.h"

static volatile sig_atomic_t sigwinch;
static volatile sig_atomic_t sigterm;

enum pstate_res {
	PSTATE_ERROR, /* halt: an error happened */
	PSTATE_CONTINUE, /* continue to loop on input (no change) */
	PSTATE_MORE, /* continue (requires more input, no change) */
	PSTATE_REDRAW, /* redraw the full window (state change) */
	PSTATE_REDRAW_STATE, /* redraw just status (state change) */
	PSTATE_EXIT, /* exit */
	PSTATE_EXIT_RAW, /* exit keeping current buffer */
};

struct pstate {
	struct termios	  termios_input; /* original termios */
	char		 *buf; /* input buffer (w/o NUL) */
	size_t		  bufsz; /* total length of buffer */
	size_t		  bufpos; /* position in buffer */
	size_t		  topmargin; /* screen top margin (rows) */
	size_t		  height; /* screen height (rows) */
	size_t		  wheight; /* window height (rows) */
	size_t		  width; /* screen width (columns) */
	size_t		  custom_jump; /* saved jump size or zero */
	size_t		  linepos; /* first line in "lines" to draw */
	const char	**lines; /* line position index */
	size_t		  linesz; /* number of lines */
	const char	 *data; /* manpage buffer */
	size_t		  datasz; /* length of data */
	char		 *search_buf; /* search buffer or NULL */
	wchar_t		 *search_buf_wc; /* wchar of search buffer */
	size_t		 *search_res; /* search results or NULL */
	size_t		  search_ressz; /* length of search_res */
	int		  search_rev; /* search is reverse */
	char		 *usermessage; /* ephemeral message for user */
};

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
	memmove(&st->buf[0], &st->buf[isz], st->bufpos - isz);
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
		memmove(&st->buf[pos - rel], &st->buf[pos],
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
		return PSTATE_CONTINUE;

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
	if (offset == 0 || st->linepos + st->wheight >= st->linesz)
		return PSTATE_CONTINUE;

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
			    "jumped to search lines %zu/%zu",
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
	free(st->search_buf);
	free(st->search_buf_wc);
	st->search_buf = NULL;
	st->search_buf_wc = NULL;
}

/*
 * Search the text for lines with a match.  Does nothing if
 * "st->search_buf" has not been set.  It clears out any existing search
 * results and populates the "st->search_res" with results from the line
 * buffer.  THIS SHOULD BE RE-RUN WHENEVER THE LINE BUFFER CHANGES, ELSE
 * SEARCH RESULTS WILL BE MEANINGLESS. If no results are found, clears
 * "st->search_buf" and "st->search_res".  The search buffer remains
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
	const char	*match; /* match in current line */
	void		*p;
	size_t		 sblen, /* length of search key */
			 i,
			 sz; /* size of current line */
	const size_t	 saveressz = st->search_ressz; /* saved */

	if (st->search_buf == NULL)
		return PSTATE_CONTINUE;

	/* Clear out existing search results. */

	search_res_free(st);
	free(st->usermessage);
	st->usermessage = NULL;

	if (st->search_buf[0] == '\0') {
		search_free(st);
		/* Force re-paint of old highlighted results. */
		return saveressz > 0 ? PSTATE_REDRAW :
		    PSTATE_REDRAW_STATE;
	}

	sblen = strlen(st->search_buf);

	/* Search through all lines looking for a single match. */

	for (i = 0; i < st->linesz - 1; i++) {
		sz = i + 1 == st->linesz ?
		    &st->data[st->datasz - 1] - st->lines[i] :
		    (st->lines[i + 1] - st->lines[i]) - 1;
		match = memmem(st->lines[i], sz, st->search_buf, sblen);
		if (match == NULL)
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
	const char	*line; /* current line */
	void		*p;
	wchar_t		 wch; /* converted wchar */
	int		 wchvis; /* visible columns of wch */
	size_t		 i, /* search result index */
			 j, /* line that search result appears on */
			 pos, /* byte position in line */
			 vis, /* visible columns until "pos" in line */
			 sz, /* length of search string */
			 vissz, /* visible length of search string */
			 linesz, /* length of current line */
			 bufpos = 0, /* position in output buffer */
			 ansisz; /* size of current word highlight */
	unsigned char	 ch; /* current character */

	if (st->search_ressz == 0)
		return 0;

	/* NUL terminate at outset.  (Happens on resize as well.) */

	if (*bufsz > 0)
		(*buf)[0] = '\0';

	/* Get byte length and visible columns of search. */

	assert(st->search_buf != NULL);
	assert(st->search_buf_wc != NULL);
	sz = strlen(st->search_buf);
	vissz = wcswidth(st->search_buf_wc, sz /* ??? */);

	for (i = 0; i < st->search_ressz; i++) {
		j = st->search_res[i];
		line = st->lines[j];
		
		/* Ignore if before current, stop if after window. */

		if (j < st->linepos)
			continue;
		if (j >= st->linepos + st->wheight - 1)
			break;

		/* Length of line. */

		linesz = j + 1 == st->linesz ?
		    &st->data[st->datasz - 1] - line :
		    (st->lines[j + 1] - line) - 1;

		/*
		 * Step through line looking for matches.
		 * Carefully count up visible characters, because the
		 * ANSI positional escape will use those, not bytes.
		 * In the event of bad UTF-8 or other error, just bail
		 * out of the current line.
		 */

		for (vis = pos = 0; pos <= linesz - sz; ) {
			/*
			 * Invisible ANSI escape: skip to the end.
			 * FIXME: OCS8.
			 */

			if (line[pos] == '\e') {
				pos++;
				while (pos < linesz && line[pos] != 'm')
					pos++;
				if (pos == linesz)
					break;
				pos++;
				continue;
			}

			if (strncmp(&line[pos], st->search_buf, sz) != 0) {
				ch = (unsigned char)line[pos];
				if (isascii(ch)) {
					vis++;
					pos++;
					continue;
				}

				/*
				 * Don't actually parse the UTF-8, just
				 * try to see how many bytes.  On a bad
				 * sequence, just abort the line.
				 */

				if ((ch & 0xE0) == 0xC0)
					ansisz = 2;
				else if ((ch & 0xF0) == 0xE0)
					ansisz = 3;
				else if ((ch & 0xF8) == 0xF0)
					ansisz = 4;
				else
					break;

				if (pos + ansisz > linesz)
					break;
				assert(ansisz < sizeof(ansibuf));
				memcpy(ansibuf, &line[pos], ansisz);
				ansibuf[ansisz] = '\0';
				if (mbtowc(&wch, ansibuf, ansisz) <= 0 ||
				    (wchvis = wcwidth(wch)) < 0)
					break;

				pos += ansisz;
				vis += (size_t)wchvis;
				continue;
			}

			/*
			 * ANSI buffer to jump to row/column (both
			 * starting at 1) and then reverse highlight.
			 */

			ansisz = snprintf(ansibuf, sizeof(ansibuf),
			    "\e[%zu;%zuH\e[7m", (j - st->linepos) + 1,
			    vis + 1);

			/* Allocate buffer space and concatenate. */

			if (bufpos + ansisz + sz + 4 + 1 > *bufsz) {
				*bufsz = bufpos + ansisz + sz + 4 + 1;
				if ((p = realloc(*buf, *bufsz)) == NULL)
					return -1;
				*buf = p;
				(*buf)[bufpos] = '\0';
			}

			strlcat(*buf, ansibuf, *bufsz);
			strlcat(*buf, st->search_buf, *bufsz);
			strlcat(*buf, "\e[0m", *bufsz);

			bufpos += ansisz + sz + 4;
			pos += sz;
			vis += vissz;
			continue;
		}
	}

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
	case 'R': /* redraw */
		return PSTATE_REDRAW;
	case 'q': /* quit */
		return PSTATE_EXIT;
	case 'Q': /* quit raw */
		return PSTATE_EXIT_RAW;
	case 'h': /* quit raw */
		free(st->usermessage);
		st->usermessage = strdup("see mandoc-pager(7) for help");
		return PSTATE_REDRAW_STATE;
	case '\006': /* down page */
	case 'f':
	case ' ':
		return input_down(st, st->wheight - 1);
	case '\002': /* up page */
	case 'b':
		return input_up(st, st->wheight - 1);
	case 'G': /* end of file */
		return input_down(st, st->linesz);
	case 'g': /* beginning of file */
		return input_up(st, st->linesz);
	case 'e': /* down line */
	case 'j':
	case '\n':
		return input_down(st, 1);
	case 'k': /* up line */
		return input_up(st, 1);
	case '\004': /* down half page */
	case 'd':
		return input_down(st, st->custom_jump ?
		    st->custom_jump : st->wheight / 2);
	case '\025': /* up half page */
	case 'u':
		return input_up(st, st->custom_jump ?
		    st->custom_jump : st->wheight / 2);
	case 'n': /* next search location after current */
		return !st->search_rev ? 
		    search_next(st) : search_previous(st);
	case 'N': /* previous search location after current */
		return st->search_rev ? 
		    search_next(st) : search_previous(st);
	case '\033':
		if (*pos + 1 >= st->bufpos)
			return PSTATE_MORE;
		(*pos)++;
		switch (st->buf[*pos]) {
		case '[':
			if (*pos + 1 >= st->bufpos)
				return PSTATE_MORE;
			(*pos)++;
			switch (st->buf[*pos]) {
			case 'B': /* down line (arrow key) */
				return input_down(st, 1);
			case 'A': /* up line (arrow key) */
				return input_up(st, 1);
			case 'H': /* beginning of file (home key) */
				return input_up(st, st->linesz);
			case 'F': /* end of file (end key) */
				return input_down(st, st->linesz);
			case '6':
				if (*pos + 1 >= st->bufpos)
					return PSTATE_MORE;
				(*pos)++;
				switch (st->buf[*pos]) {
				case '~': /* down page (page-down) */
					return input_down(st,
					    st->wheight - 1);
				default:
					break;
				}
				break;
			case '5':
				if (*pos + 1 >= st->bufpos)
					return PSTATE_MORE;
				(*pos)++;
				switch (st->buf[*pos]) {
				case '~': /* up page (page-up) */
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
	size_t	 	 i,
			 mbsz;
	enum pstate_res	 res;

	assert (st->buf[0] == '?' || st->buf[0] == '/');

	/* Nothing to search for yet... */

	if (st->bufpos == 1)
		return PSTATE_REDRAW_STATE;

	/* Toggle forward/backward every time. */

	st->search_rev = st->buf[0] == '?';

	for (i = 1; i < st->bufpos; i++) {
		switch (st->buf[i]) {
		case '\n':
			search_free(st);

			/*
			 * End of search query.  Copy over search
			 * buffer, generate results, and kick to the
			 * next result (if found).
			 */

			st->search_buf = strndup(st->buf + 1,
			    i - 1);
			if (st->search_buf == NULL)
				return PSTATE_ERROR;
			mbsz = mbstowcs(NULL, st->search_buf, 0);
			if (mbsz == (size_t)-1)
				return PSTATE_ERROR;
			st->search_buf_wc = malloc(mbsz + 1);
			if (st->search_buf_wc == NULL)
				return PSTATE_ERROR;
			mbstowcs(st->search_buf_wc, st->search_buf,
			    mbsz + 1);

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
		case '\025': /* erase line */
			return input_buf_shift(st, i + 1, i,
			    PSTATE_REDRAW_STATE);
		case '\b': /* remove from buffer */
		case 127:
			/* FIXME: deleting over UTF-8. */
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
	char	 nbuf[32]; /* "count" buffer */
	size_t	 sz, i;

	assert(isdigit((unsigned char)st->buf[0]));

	/*
	 * A COUNT number prior to some of the anvigation commands will
	 * use those to override the default amount to move.
	 */

	if (st->bufpos == 1 ||
	    isdigit((unsigned char)st->buf[st->bufpos - 1])) {
		/* Drop overly-large number. */
		if (st->bufpos >= sizeof(nbuf) - 1)
			st->bufpos = 0;
		return PSTATE_REDRAW_STATE;
	}
	
	/* Format the count w/o the command. */

	for (i = 0; i < st->bufpos; i++)
		if (!isdigit((unsigned char)st->buf[i]))
			break;

	assert(i < sizeof(nbuf));
	memcpy(nbuf, st->buf, i);
	nbuf[i] = '\0';
	sz = strtonum(nbuf, 0, INT_MAX, NULL);

	/* Process the command. */

	switch (st->buf[i]) {
	case '\b': /* remove from buffer */
	case 127:
		return input_buf_shift(st, i + 1, 2,
		    PSTATE_REDRAW_STATE);
	case '\004': /* scroll down */
	case 'd':
		if (sz == 0 && st->custom_jump == 0)
			sz = st->wheight / 2;
		else if (sz == 0)
			sz = st->custom_jump;
		else
			st->custom_jump = sz;
		/* FALLTHROUGH */
	case ' ': /* scroll down */
	case '\n':
	case 'e':
	case '\006':
	case 'f':
	case 'j':
		return input_buf_reset(st, i + 1,
		    input_down(st, sz == 0 ? 1 : sz));
	case 'u':
		if (sz == 0 && st->custom_jump == 0)
			sz = st->wheight / 2;
		else if (sz == 0)
			sz = st->custom_jump;
		else
			st->custom_jump = sz;
		/* FALLTHROUGH */
	case '\002':
	case 'b':
	case 'k':
		return input_buf_reset(st, i + 1,
		    input_up(st, sz == 0 ? 1 : sz));
	case 'G': /* go to specific index */
	case 'g':
		st->linepos = sz < 2 ? 0 : sz - 1;
		return input_buf_reset(st, i + 1, PSTATE_REDRAW);
	case '\033':
		if (i + 2 > st->bufpos)
			return PSTATE_MORE;
		switch (st->buf[i + 1]) {
		case '[':
			if (i + 3 > st->bufpos)
				return PSTATE_MORE;
			switch (st->buf[i + 2]) {
			case 'B': /* page down */
				return input_buf_reset(st,
				    i + 3, input_down(st, sz));
			case 'A': /* page up */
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
	assert(st->buf[0] == '?' || st->buf[0] == '/' ||
	    isdigit((unsigned char)st->buf[0]));

	if (st->buf[0] == '?' || st->buf[0] == '/')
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
	size_t		 i;
	enum pstate_res	 res, /* stateless result (accumulative) */
			 nres; /* temporary result */
	ssize_t		 ssz; /* size read from stdin */
	void		*p; /* for reallocating */

	/* Read a fixed buffer and copy into the command buffer. */

	if ((ssz = read(STDIN_FILENO, buf, 1)) < 0)
		return PSTATE_ERROR;
	else if (ssz == 0)
		return PSTATE_CONTINUE;

	if (st->bufpos + ssz > st->bufsz) {
		p = realloc(st->buf, st->bufpos + ssz);
		if (p == NULL)
			return PSTATE_ERROR;
		st->bufsz = st->bufpos + ssz;
		st->buf = p;
	}
	memcpy(&st->buf[st->bufpos], buf, ssz);
	st->bufpos += ssz;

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
		if (st->buf[i] == '?' || st->buf[0] == '/' ||
		    isdigit((unsigned char)st->buf[i]))
			break;
		switch ((nres = input_stateless(st, &i))) {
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
	else
		sigterm = 1;
}

/*
 * The usual "check if a string in a binary buffer equals the given
 * string" dance.  Return zero on no-match, non-zero on match.
 */
static int
format_eq(const char **cp, size_t *sz, const char *match, size_t msz)
{
	if (*sz < msz || strncmp(*cp, match, msz) != 0)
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
 * Put a string into the format string buffer.  Does nothing on failure.
 */
static void
format_puts(struct pstate *st, char **status, size_t *statussz,
    size_t *statuspos, size_t *visible, const char *cp)
{
	size_t	 sz;

	sz = strlen(cp);
	if (*visible + sz >= st->width)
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
	if (*visible + 1 >= st->width)
		return;
	if (!format_grow(status, *statuspos, 2, statussz))
		return;
	(*status)[*statuspos] = c;
	(*status)[*statuspos + 1] = '\0';
	(*statuspos)++;
	(*visible)++;
}

/*
 * Format a line using built-in formatters and place it into the
 * unterminated "status" buffer. Return the number of bytes in the
 * status string.
 */
static size_t
format_line(struct pstate *st, const char *fmt, char **status,
    size_t *statussz)
{
	char		 nbuf[32]; /* buffer for number formatting */
	const char	*cp; /* position in "fmt" */
	size_t		 pos = 0, /* position in "status" */
			 visible = 0, /* visible chars in "status" */
			 i, j,
			 spanlen, /* computed span length */
			 sz, /* bytes remaining in "cp" */
			 spans = 0; /* number of spans */

	assert(fmt != NULL);
	cp = fmt;
	sz = strlen(fmt);

	/*
	 * Start with replacing all fields that contain content.
	 * FIXME: do this smarter.  For example, $input should get a
	 * minimum of 16 characters regardless, as it's the most
	 * important.  Then comes the user message.  Then come the
	 * remainder.
	 */

	while (*cp != '\0') {
		assert(sz > 0);
		if (*cp != '$') {
			format_putchar(st, status, statussz, &pos,
			    &visible, *cp++);
			sz--;
			continue;
		}
		if (format_eq(&cp, &sz, "$input", 6)) {
			if (st->bufpos == 0 ||
			    (st->buf[0] != '/' && st->buf[0] != '?'))
				format_putchar(st, status,
				    statussz, &pos, &visible, ':');

			for (i = 0; i < st->bufpos; i++) {
				/* Escape the escape. */
				if ((unsigned char)st->buf[i] <= '\033') {
					format_putchar(st, status,
					    statussz, &pos,
					    &visible, '^');
					format_putchar(st, status,
					    statussz, &pos,
					    &visible, '@' + st->buf[i]);
				} else
					format_putchar(st, status,
					    statussz, &pos,
					    &visible, st->buf[i]);
			}
			format_putchar(st, status, statussz, &pos,
			    &visible, '_');
			continue;
		} else if (format_eq(&cp, &sz, "$usermessage", 12)) {
			if (st->usermessage == NULL)
				continue;
			format_puts(st, status, statussz, &pos,
			    &visible, st->usermessage);
			continue;
		} else if (format_eq(&cp, &sz, "$current", 8)) {
			snprintf(nbuf, sizeof(nbuf), "%zu",
			    st->linepos + 1);
			format_puts(st, status, statussz, &pos,
			    &visible, nbuf);
			continue;
		} else if (format_eq(&cp, &sz, "$total", 6)) {
			snprintf(nbuf, sizeof(nbuf), "%zu",
			    st->linesz);
			format_puts(st, status, statussz, &pos,
			    &visible, nbuf);
			continue;
		} else if (format_eq(&cp, &sz, "$percent", 8)) {
			snprintf(nbuf, sizeof(nbuf), "%zu%%",
			    (size_t)((st->linepos + st->wheight) /
				    (double)st->linesz * 100.0));
			format_puts(st, status, statussz, &pos,
			    &visible, nbuf);
			continue;
		} else if (sz >= 5 && strncmp(cp, "$span", 5) == 0)
			spans++;

		format_putchar(st, status, statussz, &pos, &visible,
		    *cp++);
	}

	/*
	 * Fill in the spans: divide up the remaining space, then
	 * distribute it to each span entry.
	 * TODO: remainder in last span.
	 * FIXME: if the buffer isn't big enough, it won't write the
	 * full "$span" text over, so this will have a partial string
	 * only.
	 */

	if (spans > 0) {
		assert(visible >= 5 * spans);
		spanlen = (st->width - visible + (5 * spans)) / spans;
		for (i = 0; spans > 0 && i < pos; ) {
			if ((*status)[i] == '$' &&
			    strncmp(&(*status)[i], "$span", 5) == 0) {
				format_grow(status, pos, spanlen, statussz);
				memmove(&(*status)[i + spanlen],
				    &(*status)[i + 5], pos - (i + 5));
				pos -= 5;
				for (j = 0; j < spanlen; j++)
					(*status)[i++] = ' ';
				pos += spanlen;
				visible += spanlen;
				spans--;
			} else
				i++;
		}
	}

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

int
libpager_run(const struct libpager *pager, const char *header,
    const char *footer)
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
	void		 *p;
	ssize_t		  ssz;
	size_t		  i, j, sz, nsz,
			  oldwidth = 0, /* width in last draw */
			  oldheight = 0, /* heigth in last draw */
			  windowsz = 0, /* byte size of window */
			  highlightsz = 0,
			  curheight, /* rows to draw */
			  headbufsz = 0, /* header buffer bytes */
			  footbufsz = 0; /* footer buffer bytes */
	int		  rc = 0, /* function return */
			  redraw = 2; /* 0 no, 1 status, 2 full */

	sigwinch = sigterm = 0;

	/*
	 * FIXME: if $input isn't specified, put it at the beginning of
	 * the format string regardless.
	 */

	if (footer == NULL)
		footer = "$input $usermessage";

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

	sigemptyset(&bmask);
	sigaddset(&bmask, SIGWINCH);
	sigaddset(&bmask, SIGINT);
	sigaddset(&bmask, SIGTERM);
	sigaddset(&bmask, SIGQUIT);

	sigprocmask(SIG_BLOCK, &bmask, &mask);
	st.topmargin = header != NULL;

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
			 * If the width of the terminal has changed (or
			 * just been initialised), regenerate the
			 * content into the requested width, then index
			 * into a line buffer.
			 */

			if (oldwidth != st.width ||
			    oldheight != st.height)
				redraw = 2;

			if (oldwidth != st.width) {
				st.data = pager->process(pager->arg,
				    st.width, &st.datasz);
				if (st.datasz == 0)
					goto err;
				st.linesz = 1;
				for (i = 0; i < st.datasz; i++)
					if (st.data[i] == '\n')
						st.linesz++;
				p = reallocarray(st.lines, st.linesz,
				    sizeof(char *));
				if (p == NULL)
					goto err;
				st.lines = p;
				st.lines[0] = st.data;
				for (i = 0, j = 1; i < st.datasz; i++) {
					if (st.data[i] != '\n')
						continue;
					assert(j < st.linesz);
					st.lines[j++] = &st.data[i + 1];
				}

				/* Remember to update search! */

				if (search_text(&st) == PSTATE_ERROR)
					goto err;
			}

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
			} else {
				if (st.linepos + st.wheight > st.linesz) {
					st.linepos = st.linesz - st.wheight;
					curheight = st.linesz;
				} else {
					curheight = st.linepos + st.wheight;
				}
			}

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

				if (header != NULL) {
					sz = format_line(&st, header,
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
				 * ASIDE: clipping and recovering
				 * clipped text.  I wanted to have a
				 * left-shift move the pager to the
				 * right and show clipped text.  It's
				 * possible to left-shift with the
				 * following sequence after each line
				 * (but before the newline):
				 *
				 * "\033[1G\033[20P" (shift "20" glyphs)
				 *
				 * However, the clipped region CANNOT be
				 * recovered like this: it's gone.
				 *
				 * I tried combinations of wrapping and
				 * line clearing, but these don't work:
				 * the line is cleared *after* the wrap,
				 * so it would only clear the last
				 * wrapped line.
				 *
				 * The only elegant way to do this is to
				 * manually step through the SGR and
				 * UTF-8 and count characters.
				 */

				sz = curheight == st.linesz ?
					&st.data[st.datasz - 1] -
					 st.lines[st.linepos] :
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

				sz = format_line(&st, footer, &footbuf,
				    &footbufsz);
				window_resize(&window, &windowsz,
				    nsz + sz);
				memcpy(window + nsz, footbuf, sz);
				nsz += sz;

				ssz = search_highlight(&st, &highlight,
				    &highlightsz);
				if (ssz < 0)
					goto err;
				sz = (size_t)ssz;
				window_resize(&window, &windowsz,
				    nsz + sz);
				memcpy(window + nsz, highlight, sz);
				nsz += sz;
			} else {
				nsz = 5;
				window_resize(&window, &windowsz, nsz);
				memcpy(window, "\033[2K\r", nsz);
				sz = format_line(&st, footer, &footbuf,
				    &footbufsz);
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
			if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != -1) {
				st.width = ws.ws_col;
				st.height = ws.ws_row;
				st.wheight = st.height - st.topmargin;
			}
			sigterm = sigwinch = 0;
			redraw = 2;
			continue;
		} 

		switch (input(&st)) {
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

	free(st.lines);
	free(st.buf);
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
