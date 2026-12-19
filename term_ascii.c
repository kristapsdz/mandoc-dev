/* $Id: term_ascii.c,v 1.73 2026/01/07 08:23:23 schwarze Exp $ */
/*
 * Copyright (c) 2014, 2015, 2017-2020, 2025, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2010, 2011 Kristaps Dzonsons <kristaps@bsd.lv>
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

#include <sys/types.h>

#include <assert.h>
#include <ctype.h>
#include <inttypes.h>
#if HAVE_WCHAR
#include <langinfo.h>
#include <locale.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if HAVE_WCHAR
#include <wchar.h>
#endif

#include "mandoc.h"
#include "mandoc_aux.h"
#include "out.h"
#include "roff.h"
#include "term.h"
#include "manconf.h"
#include "main.h"

/*
 * Encoding for the terminal fonts: ANSI escapes (old school),
 * \b-escapes (oldest school), or none at all.  The last is, as of this
 * writing, only used by -Tmarkdown to internally format tables.
 */
enum	termesc {
	TERMESC_NONE,
	TERMESC_BS,
	TERMESC_ANSI,
};

static	struct termp	 *ascii_init(FILE *, enum termenc, const struct manoutput *);
static	int		  ascii_hspan(const struct termp *,
				const struct roffsu *);
static	size_t		  ascii_getwidth(const struct termp *, uint32_t, uint32_t);
static	void		  ascii_advance(struct termp *, size_t);
static	void		  ascii_begin(struct termp *);
static	void		  ascii_end(struct termp *);
static	void		  ascii_endline(struct termp *, int);
static	void		  ascii_letter(struct termp *, uint32_t);
static	void		  ascii_setwidth(struct termp *, int, size_t);

#if HAVE_WCHAR
static	size_t		  locale_getwidth(const struct termp *, uint32_t, uint32_t);
#endif

/*
 * Beyond flags, this maintains two control codes: the in-flight and
 * pending.  These are required for ANSI, mostly, as it operates on
 * sequences of characters instead of character-by-character.
 *
 * The in-flight control code has already been opened (ANSI escape
 * output), while the pending control code has not.  When a control code
 * is received, it's added as "pcntrl" (pending).  When the next
 * non-space character is output, the current "lcntrl" (in-flight) is
 * closed, and "pcntrl" opened and moved into "lcntrl".  When
 * white-space is encountered, "lcntrl" is closed (if open) and moved
 * back into to "pcntrl".
 *
 * This keep ANSI escapes tight around printable words.
 */
struct	termp_ascii {
	uint32_t	 lcntrl;	/* in-flight control code */
	uint32_t	 pcntrl;	/* pending control code */
	enum termesc	 esc;		/* escape modes */
	char		*url;		/* pending URL */
	unsigned int	 ansi_opts;
#define TERMESC_ANSI_COLOUR (1u << 1)	/* if ANSI, allow colour escapes */
#define TERMESC_ANSI_OSC8   (1u << 2)	/* if ANSI, allow OSC8 link */
};

/*
 * Output an ANSI escape to the terminal.  This will never contain any
 * non-ASCII characters.
 */
static void
put_escape(struct termp *p, const char *str)
{
	(void)fputs(str, p->out);
}

/*
 * Output a character code to the terminal.  The "ch" may be a non-ASCII
 * character requiring conversion.
 */
static void
put_char(struct termp *p, uint32_t ch)
{
#if HAVE_WCHAR
	if (ch > 127) {
		char buf[MB_CUR_MAX + 1];
		size_t b;

		/*
		 * Why this ridiculous dance?  The output stream p->out may
		 * have been opened with open_memstream(), which doesn't accept
		 * wide-character fputwc() here (you can't change
		 * open_memstream into wide-character aligned, and
		 * open_wmemstream is buggy EVERYWHERE).  So convert here to
		 * multi-byte and pass to the byte-oriented output.
		 */

		if ((b = wctomb(buf, ch)) > 0) {
			buf[b] = '\0';
			(void)fputs(buf, p->out);
		}
		return;
	}
#endif /* HAVE_WCHAR */
	(void)fputc(ch, p->out);
}

/*
 * Only used by \b-encoding: once a printable has been output, it may
 * need be post-encoded.
 */
static void
letter_post(struct termp *p, uint32_t arg)
{
	assert(!TERMBIT_ACTIVE(arg));

	if (p->ascii->esc != TERMESC_BS ||
	    !(arg == ASCII_HYPH || arg > 127 || isgraph(arg)))
		return;

	if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BOLD) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_CB)) {
		put_char(p, '\b');
		put_char(p, arg);
	}
}

/*
 * Transition mode: move from "oldc" (usually p->ascii->lcntrl) into
 * "newc" (usually p->ascii->pcntrl).  This is only relevant to ANSI,
 * although it should be called for all modes, since ANSI requires
 * setting up and tearing down modes in-band.
 */
static void
control_mode(struct termp *p, uint32_t newc, uint32_t oldc)
{
	char	 		 buf[32];
	uint32_t		 mode = 0;
	size_t			 sz, i;
	const struct termp_clr	*clr;

	if (p->ascii->esc != TERMESC_ANSI)
		return;

	/*
	 * Consolidate the ANSI font values as bits in a single
	 * uint32_t.  This is because (1) there are less than 32 ANSI
	 * codes and (2) the same code may be more than once, so this
	 * gathers all the fonts a once.  Don't handle colours in
	 * this--that's done after.
	 */

	 /* Begin with italics. */

	if (!TERMBIT_ISSET(oldc, TERMBITS_ITALIC) &&
	    TERMBIT_ISSET(newc, TERMBITS_ITALIC))
		mode |= (1u << 2);
	if (TERMBIT_ISSET(oldc, TERMBITS_ITALIC) &&
	    !TERMBIT_ISSET(newc, TERMBITS_ITALIC))
		mode |= (1u << 22);

	/* Bold-italics. */

	if (!TERMBIT_ISSET(oldc, TERMBITS_BI) &&
	    TERMBIT_ISSET(newc, TERMBITS_BI))
		mode |= (1u << 0) | (1u << 2);
	if (TERMBIT_ISSET(oldc, TERMBITS_BI) &&
	    !TERMBIT_ISSET(newc, TERMBITS_BI))
		mode |= (1u << 21) | (1u << 22);

	/* Bold. */

	if (!TERMBIT_ISSET(oldc, TERMBITS_BOLD) &&
	    TERMBIT_ISSET(newc, TERMBITS_BOLD))
		mode |= (1u << 0);
	if (TERMBIT_ISSET(oldc, TERMBITS_BOLD) &&
	    !TERMBIT_ISSET(newc, TERMBITS_BOLD))
		mode |= (1u << 21);

	/* Underline. */

	if (!TERMBIT_ISSET(oldc, TERMBITS_UNDER) &&
	    TERMBIT_ISSET(newc, TERMBITS_UNDER))
		mode |= (1u << 3);
	if (TERMBIT_ISSET(oldc, TERMBITS_UNDER) &&
	    !TERMBIT_ISSET(newc, TERMBITS_UNDER))
		mode |= (1u << 23);

	/* Serialise the ANSI escapes into an prefix. */

	buf[0] = '\0';
	for (i = 0; i < 32; i++)
		if (mode & (1u << i)) {
			sz = strlen(buf);
			snprintf(buf + sz, sizeof(buf) - sz,
				"%s%zu", sz > 0 ? ";" : "\e[", i + 1);
		}

	/* Colour (OPTIONAL). */

	if (p->ascii->ansi_opts & TERMESC_ANSI_COLOUR) {
		/*
		 * Append any colour ANSI values as well.  No need for
		 * bit fields here: these values will only be used once.
		 * Since the colour field consists of both a control bit
		 * and the colour itself, check the colour field as well
		 * when seeing whether to change.
		 */
		if ((!TERMBIT_ISSET
		     (oldc, TERMBITS_COLOUR) &&
		     TERMBIT_ISSET(newc, TERMBITS_COLOUR)) ||
		    (TERMBIT_ISSET(oldc, TERMBITS_COLOUR) &&
		     TERMBIT_ISSET(newc, TERMBITS_COLOUR) &&
		     (oldc & 0xffff) != (newc & 0xffff))) {
			sz = strlen(buf);
			clr = &p->colourlist[newc & 0xffff];
			if (clr->mode == TERMCMODE_RGB)
				snprintf(buf + sz, sizeof(buf) - sz,
				    "%s38;2;%" PRIu8 ";%"
				    PRIu8 ";%" PRIu8,
				    sz > 0 ? ";" : "\e[",
				    clr->clr.rgb[0],
				    clr->clr.rgb[1],
				    clr->clr.rgb[2]);
			else if (clr->mode == TERMCMODE_ANSI256)
				snprintf(buf + sz, sizeof(buf) - sz,
				    "%s38;5;%" PRIu8,
				    sz > 0 ? ";" : "\e[",
				    clr->clr.ansi256);
			else
				snprintf(buf + sz, sizeof(buf) - sz,
				    "%s%" PRIu8, 
				    sz > 0 ? ";" : "\e[",
				    clr->clr.ansi);
		}
		if (TERMBIT_ISSET
		    (oldc, TERMBITS_COLOUR) &&
		    !TERMBIT_ISSET(newc, TERMBITS_COLOUR)) {
			sz = strlen(buf);
			snprintf(buf + sz, sizeof(buf) - sz,
			    "%s39", sz > 0 ? ";" : "\e[");
		}
	}

	/* If an escape exists, write it with the trailing "m" token. */

	if (buf[0] != '\0') {
		strlcat(buf, "m", sizeof(buf));
		put_escape(p, buf);
	}

	/* OSC8 link (OPTIONAL).  Put in their own special sequence. */

	if (p->ascii->ansi_opts & TERMESC_ANSI_OSC8) {
		/*
		 * FIXME: this buffers the URL code, but is it ever
		 * possible that two URLs are output in sequence with
		 * different URL values?
		 */
		if (!TERMBIT_ISSET
		    (oldc, TERMBITS_URL_START) &&
		    TERMBIT_ISSET(newc, TERMBITS_URL_START)) {
			assert(p->ascii->url != NULL);
			put_escape(p, "\e]8;;");
			put_escape(p, p->ascii->url);
			put_escape(p, "\e\\");
		}
		if (TERMBIT_ISSET
		    (oldc, TERMBITS_URL_START) &&
		    !TERMBIT_ISSET(newc, TERMBITS_URL_START)) {
			put_escape(p, "\e]8;;\e\\");
			/*
			 * May be NULL if temporarily swapped during
			 * endline.
			 */
			free(p->ascii->url);
			p->ascii->url = NULL;
		}
	}
}

/*
 * If a control code is pending when getting ready to output a printable
 * character, change mode and move it to in-flight.  For \b-encoding:
 * when a printable will be output, it may need be pre-encoded.
 */
static void
letter_pre(struct termp *p, uint32_t arg)
{
	assert(!TERMBIT_ACTIVE(arg));

	if (!(arg == ASCII_HYPH || arg > 127 || isgraph(arg)))
		return;

	/* If a control code is pending, switch into it. */

	if (p->ascii->pcntrl) {
		control_mode(p, p->ascii->pcntrl, p->ascii->lcntrl);
		p->ascii->lcntrl = p->ascii->pcntrl;
		p->ascii->pcntrl = 0;
	}

	if (p->ascii->esc == TERMESC_BS) {
		if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_UNDER) ||
		    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) ||
		    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_CI) ||
		    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_ITALIC)) {
			put_char(p, '_');
			put_char(p, '\b');
		}
	}
}

/*
 * If the control bit has been set, perform bookkeeping or conditionally
 * set the pending control code.
 */
static void
letter_code(struct termp *p, uint32_t arg)
{
	size_t	 sz;

	assert(TERMBIT_ACTIVE(arg));

	/*
	 * If in a URL sequence, save into the current URL.  If in or
	 * ending it, don't save the code as pending but just return:
	 * this is only used for aggregation, and will have no other
	 * control code bits set besides the URL ones.
	 */

	if (TERMBIT_ISSET(arg, TERMBITS_URL)) {
		assert(p->ascii->url != NULL);
		sz = strlen(p->ascii->url);
		p->ascii->url = mandoc_realloc(p->ascii->url, sz + 2);
		p->ascii->url[sz] = (char)(arg & 0xffff);
		p->ascii->url[sz + 1] = '\0';
		return;
	}
	if (TERMBIT_ISSET(arg, TERMBITS_URL_END))
		return;

	if (TERMBIT_ISSET(arg, TERMBITS_URL_START)) {
		if (p->ascii->url != NULL)
			free(p->ascii->url);
		p->ascii->url = mandoc_malloc(1);
		p->ascii->url[0] = '\0';
	}

	/* Set the last-seen control code. */

	p->ascii->pcntrl = arg;
}

static struct termp *
ascii_init(FILE *out, enum termenc enc, const struct manoutput *outopts)
{
#if HAVE_WCHAR
	char		*v;
#endif
	struct termp	*p;
 	size_t		 width = 78,
 			 max_visible = 78;

	p = mandoc_calloc(1, sizeof(*p));
 	p->out = out;
	p->tcol = p->tcols = mandoc_calloc(1, sizeof(*p->tcol));
	p->maxtcol = 1;

	p->line = 1;
	p->defindent = 5;
	p->fontq = mandoc_reallocarray(NULL,
	     (p->fontsz = 8), sizeof(*p->fontq));
	p->fontq[0] = p->fontl = TERMFONT_NONE;
	p->ascii = mandoc_calloc(1, sizeof(*p->ascii));

	p->begin = ascii_begin;
	p->end = ascii_end;
	p->hspan = ascii_hspan;
	p->type = TERMTYPE_CHAR;
	p->enc = TERMENC_ASCII;
	p->advance = ascii_advance;
	p->endline = ascii_endline;
	p->letter = ascii_letter;
	p->setwidth = ascii_setwidth;
	p->getwidth = ascii_getwidth;

#if HAVE_WCHAR
	if (enc != TERMENC_ASCII) {

		/*
		 * Do not change any of this to LC_ALL.  It might break
		 * the formatting by subtly changing the behaviour of
		 * various functions, for example strftime(3).  As a
		 * worst case, it might even cause buffer overflows.
		 */

		v = enc == TERMENC_LOCALE ?
		    setlocale(LC_CTYPE, "") :
		    setlocale(LC_CTYPE, UTF8_LOCALE);

		/*
		 * We only support UTF-8,
		 * so revert to ASCII for anything else.
		 */

		if (v != NULL &&
		    strcmp(nl_langinfo(CODESET), "UTF-8") != 0)
			v = setlocale(LC_CTYPE, "C");

		if (v != NULL && MB_CUR_MAX > 1) {
			p->enc = TERMENC_UTF8;
			p->getwidth = locale_getwidth;
		}
	}
#endif /* HAVE_WCHAR */
 
 	/*
 	 * Algorithm for computing screen width: if a fixed size is
 	 * given, use it, but truncate to the visible screen.
 	 *
 	 * If a variable size is given, compute the width from either
 	 * the screen width or a fixed screen width (78 characters) if
 	 * not set.  Then bracket that with the minimum and maximum
 	 * given.
 	 *
 	 * The fallback is 78 characters.
 	 */
 
 	if (outopts->width_fixed) {
 		width = outopts->width_fixed;
 		if (outopts->width_visible &&
 		    width > outopts->width_visible) 
 			width = outopts->width_visible;
 	} else if (outopts->width_min || outopts->width_max) {
 		if (outopts->width_visible)
 			max_visible = outopts->width_visible;
 		width = max_visible * outopts->width_percent;
 		if (outopts->width_min &&
 		    width < outopts->width_min)
 			width = outopts->width_min;
 		if (outopts->width_max &&
 		    width > outopts->width_max)
 			width = outopts->width_max;
 	}
 
 	p->defrmargin = term_len(p, width);
	p->lastrmargin = p->maxrmargin = p->defrmargin;

 	if (outopts->indent == 0 && width < 66)
 		p->defindent = 3;
 	else if (outopts->indent)
		p->defindent = outopts->indent;
	if (outopts->synopsisonly)
		p->synopsisonly = 1;

	p->ascii->esc = TERMESC_BS;
#if TERMINAL_ANSI
	if (outopts->encoding != NULL &&
	    strcasecmp(outopts->encoding, "ansi") == 0)
		p->ascii->esc = TERMESC_ANSI;
#endif

	if (term_ansi_init_colour(p, outopts->colours,
	    outopts->colourmode)) {
		p->ascii->esc = TERMESC_ANSI;
		p->ascii->ansi_opts |= TERMESC_ANSI_COLOUR;
	}
	if (term_ansi_init_osc8(p, outopts->links)) {
		p->ascii->esc = TERMESC_ANSI;
		p->ascii->ansi_opts |= TERMESC_ANSI_OSC8;
	}

	if (outopts->encoding != NULL &&
	    strcasecmp(outopts->encoding, "bs") == 0)
		p->ascii->esc = TERMESC_BS;
	if (outopts->encoding != NULL &&
	    strcasecmp(outopts->encoding, "none") == 0)
		p->ascii->esc = TERMESC_NONE;

	assert(p->defindent < UINT16_MAX);
	assert(p->defrmargin < UINT16_MAX);
	return p;
}

void *
ascii_alloc(FILE *out, const struct manoutput *outopts)
{
	return ascii_init(out, TERMENC_ASCII, outopts);
}

void *
utf8_alloc(FILE *out, const struct manoutput *outopts)
{
	return ascii_init(out, TERMENC_UTF8, outopts);
}

void *
locale_alloc(FILE *out, const struct manoutput *outopts)
{
	return ascii_init(out, TERMENC_LOCALE, outopts);
}

static void
ascii_setwidth(struct termp *p, int iop, size_t width)
{
	p->tcol->rmargin = p->maxrmargin;
	if (iop > 0)
		p->maxrmargin += width;
	else if (iop == 0)
		p->maxrmargin = width ? width : p->lastrmargin;
	else if (p->maxrmargin > width)
		p->maxrmargin -= width;
	else
		p->maxrmargin = 0;
	if (p->maxrmargin > term_len(p, 1000))
		p->maxrmargin = term_len(p, 1000);
	p->lastrmargin = p->tcol->rmargin;
	p->tcol->rmargin = p->maxrmargin;
}

void
terminal_sepline(void *arg)
{
	struct termp	*p;
	size_t		 i;	/* Printed width in basic units. */
	size_t		 sz;	/* Width of a dash in basic units. */

	p = (struct termp *)arg;
	(*p->endline)(p, 0);
	sz = (*p->getwidth)(p, '-', 0);
	for (i = 0; i < p->defrmargin; i += sz)
		(*p->letter)(p, '-');
	(*p->endline)(p, 0);
	(*p->endline)(p, 0);
}

static size_t
ascii_getwidth(const struct termp *p, uint32_t c, uint32_t cntrl)
{
	if (TERMBIT_ACTIVE(c))
		return 0;

	switch (c) {
	case ASCII_BREAK:
	case ASCII_NBRZW:
	case ASCII_TABREF:
		return 0;
	default:
		return 24;
	}
}

#if HAVE_WCHAR
static size_t
locale_getwidth(const struct termp *p, uint32_t c, uint32_t cntrl)
{
	int		rc;

	if (TERMBIT_ACTIVE(c))
		return 0;
	if (c == ASCII_NBRSP)
		c = ' ';
	rc = wcwidth(c);
	if (rc < 0)
		rc = 0;
	return rc * 24;
}
#endif /* HAVE_WCHAR */

void
ascii_free(void *arg)
{
	struct termp	*p = (struct termp *)arg;

	free(p->ascii->url);
	free(p->ascii);
	term_free(p);
}

static void
ascii_letter(struct termp *p, uint32_t arg)
{
	if (TERMBIT_ACTIVE(arg)) {
		letter_code(p, arg);
		return;
	}
	letter_pre(p, arg);
	put_char(p, arg);
	letter_post(p, arg);
}

static void
ascii_begin(struct termp *p)
{
	if (p->headf != NULL)
		(*p->headf)(p, p->argf);
}

static void
ascii_end(struct termp *p)
{
	if (p->footf != NULL)
		(*p->footf)(p, p->argf);
}

/*
 * End the current line: either reset to the beginning of the columns
 * (or to the temporary indent) then output a newline.
 * This ignores "nline", as inter-paragraph spacing is the same as
 * intra-paragraph for the terminal.
 */
static void
ascii_endline(struct termp *p, int nline)
{
	uint32_t	 lcntrl = p->ascii->lcntrl;
	uint32_t	 tmp = TERMBIT_SET_SINGLE(TERMBITS_SET);
	char		*url = p->ascii->url;

	p->line++;
	if ((int)p->tcol->offset > p->ti)
		p->tcol->offset -= p->ti;
	else
		p->tcol->offset = 0;
	p->ti = 0;
	p->minbl = 0;
	p->viscol = 0;

	/*
	 * At the end of the line, close out any open escape sequences
	 * (including URLs) and re-open them after the line.  This is
	 * required by less(1), which only handles escape sequences on
	 * the current line.
	 */

	if (TERMBIT_ACTIVE(lcntrl)) {
		p->ascii->url = NULL;
		control_mode(p, tmp, lcntrl);
		p->ascii->lcntrl = tmp;
		p->ascii->url = url;
	}

	put_char(p, '\n');

	/*
	 * This is a little awkward: if a code was closed, push it into
	 * the pending code so it will be re-opened when non-whitespace
	 * begins.  However, if there's a pending code already, don't
	 * change that and let it naturally start.
	 */

	if (p->ascii->pcntrl == 0 && TERMBIT_ACTIVE(lcntrl))
		p->ascii->pcntrl = lcntrl;
}

static void
ascii_advance(struct termp *p, size_t len)
{
	size_t		 dst;	/* Destination column in basic units. */
	size_t		 sz;	/* Width of a space in basic units. */
	uint32_t	 tmp = TERMBIT_SET_SINGLE(TERMBITS_SET);
	char		*url = p->ascii->url;

	sz = (*p->getwidth)(p, ' ', 0);

	/*
	 * XXX We used to have "assert(len < UINT16_MAX)" here.
	 * that is not quite right because the input document
	 * can trigger that by merely providing large input.
	 * For now, simply truncate.
	 */
	if (len > 256 * sz)
		len = 256 * sz;

	dst = p->viscol + len;

	/*
	 * If there will be visible white-space, close out any open
	 * mode.  This is because ANSI underline (and link) will
	 * continue into the white-space if not closed.  Save the
	 * current code (and URL) and reinstate it as the pending mode,
	 * if not already set.
	 * control code.
	 */

	if (p->viscol + sz / 2 < dst) {
		p->ascii->url = NULL;
		control_mode(p, tmp, p->ascii->lcntrl);
		if (p->ascii->pcntrl == 0)
			p->ascii->pcntrl = p->ascii->lcntrl;
		p->ascii->url = url;
		p->ascii->lcntrl = tmp;
	}

	while (p->viscol + sz / 2 < dst) {
		put_char(p, ' ');
		p->viscol += sz;
	}
}

static int
ascii_hspan(const struct termp *p, const struct roffsu *su)
{
	double		 r;

	switch (su->unit) {
	case SCALE_BU:
		r = su->scale;
		break;
	case SCALE_CM:
		r = su->scale * 240.0 / 2.54;
		break;
	case SCALE_FS:
		r = su->scale * 65536.0;
		break;
	case SCALE_IN:
		r = su->scale * 240.0;
		break;
	case SCALE_MM:
		r = su->scale * 0.24;
		break;
	case SCALE_VS:
	case SCALE_PC:
		r = su->scale * 40.0;
		break;
	case SCALE_PT:
		r = su->scale * 10.0 / 3.0;
		break;
	case SCALE_EN:
	case SCALE_EM:
		r = su->scale * 24.0;
		break;
	default:
		abort();
	}
	return r > 0.0 ? r + 0.01 : r - 0.01;
}

const char *
ascii_uc2str(int uc)
{
	static const char nbrsp[2] = { ASCII_NBRSP, '\0' };
	static const char *tab[] = {
	"<NUL>","<SOH>","<STX>","<ETX>","<EOT>","<ENQ>","<ACK>","<BEL>",
	"<BS>",	"\t",	"<LF>",	"<VT>",	"<FF>",	"<CR>",	"<SO>",	"<SI>",
	"<DLE>","<DC1>","<DC2>","<DC3>","<DC4>","<NAK>","<SYN>","<ETB>",
	"<CAN>","<EM>",	"<SUB>","<ESC>","<FS>",	"<GS>",	"<RS>",	"<US>",
	" ",	"!",	"\"",	"#",	"$",	"%",	"&",	"'",
	"(",	")",	"*",	"+",	",",	"-",	".",	"/",
	"0",	"1",	"2",	"3",	"4",	"5",	"6",	"7",
	"8",	"9",	":",	";",	"<",	"=",	">",	"?",
	"@",	"A",	"B",	"C",	"D",	"E",	"F",	"G",
	"H",	"I",	"J",	"K",	"L",	"M",	"N",	"O",
	"P",	"Q",	"R",	"S",	"T",	"U",	"V",	"W",
	"X",	"Y",	"Z",	"[",	"\\",	"]",	"^",	"_",
	"`",	"a",	"b",	"c",	"d",	"e",	"f",	"g",
	"h",	"i",	"j",	"k",	"l",	"m",	"n",	"o",
	"p",	"q",	"r",	"s",	"t",	"u",	"v",	"w",
	"x",	"y",	"z",	"{",	"|",	"}",	"~",	"<DEL>",
	"<80>",	"<81>",	"<82>",	"<83>",	"<84>",	"<85>",	"<86>",	"<87>",
	"<88>",	"<89>",	"<8A>",	"<8B>",	"<8C>",	"<8D>",	"<8E>",	"<8F>",
	"<90>",	"<91>",	"<92>",	"<93>",	"<94>",	"<95>",	"<96>",	"<97>",
	"<98>",	"<99>",	"<9A>",	"<9B>",	"<9C>",	"<9D>",	"<9E>",	"<9F>",
	nbrsp,	"!",	"/\bc",	"-\bL",	"o\bx",	"=\bY",	"|",	"<section>",
	"\"",	"(C)",	"_\ba",	"<<",	"~",	"",	"(R)",	"-",
	"<degree>","+-","^2",	"^3",	"'","<micro>","<paragraph>",".",
	",",	"^1",	"_\bo",	">>",	"1/4",	"1/2",	"3/4",	"?",
	"`\bA",	"'\bA",	"^\bA",	"~\bA",	"\"\bA","o\bA",	"AE",	",\bC",
	"`\bE",	"'\bE",	"^\bE",	"\"\bE","`\bI",	"'\bI",	"^\bI",	"\"\bI",
	"Dh",	"~\bN",	"`\bO",	"'\bO",	"^\bO",	"~\bO",	"\"\bO","x",
	"/\bO",	"`\bU",	"'\bU",	"^\bU",	"\"\bU","'\bY",	"Th",	"ss",
	"`\ba",	"'\ba",	"^\ba",	"~\ba",	"\"\ba","o\ba",	"ae",	",\bc",
	"`\be",	"'\be",	"^\be",	"\"\be","`\bi",	"'\bi",	"^\bi",	"\"\bi",
	"dh",	"~\bn",	"`\bo",	"'\bo",	"^\bo",	"~\bo",	"\"\bo","/",
	"/\bo",	"`\bu",	"'\bu",	"^\bu",	"\"\bu","'\by",	"th",	"\"\by",
	"A",	"a",	"A",	"a",	"A",	"a",	"'\bC",	"'\bc",
	"^\bC",	"^\bc",	"C",	"c",	"C",	"c",	"D",	"d",
	"/\bD",	"/\bd",	"E",	"e",	"E",	"e",	"E",	"e",
	"E",	"e",	"E",	"e",	"^\bG",	"^\bg",	"G",	"g",
	"G",	"g",	",\bG",	",\bg",	"^\bH",	"^\bh",	"/\bH",	"/\bh",
	"~\bI",	"~\bi",	"I",	"i",	"I",	"i",	"I",	"i",
	"I",	"i",	"IJ",	"ij",	"^\bJ",	"^\bj",	",\bK",	",\bk",
	"q",	"'\bL",	"'\bl",	",\bL",	",\bl",	"L",	"l",	"L",
	"l",	"/\bL",	"/\bl",	"'\bN",	"'\bn",	",\bN",	",\bn",	"N",
	"n",	"'n",	"Ng",	"ng",	"O",	"o",	"O",	"o",
	"O",	"o",	"OE",	"oe",	"'\bR",	"'\br",	",\bR",	",\br",
	"R",	"r",	"'\bS",	"'\bs",	"^\bS",	"^\bs",	",\bS",	",\bs",
	"S",	"s",	",\bT",	",\bt",	"T",	"t",	"/\bT",	"/\bt",
	"~\bU",	"~\bu",	"U",	"u",	"U",	"u",	"U",	"u",
	"U",	"u",	"U",	"u",	"^\bW",	"^\bw",	"^\bY",	"^\by",
	"\"\bY","'\bZ",	"'\bz",	"Z",	"z",	"Z",	"z",	"s",
	"b",	"B",	"B",	"b",	"6",	"6",	"O",	"C",
	"c",	"D",	"D",	"D",	"d",	"d",	"3",	"@",
	"E",	"F",	",\bf",	"G",	"G",	"hv",	"I",	"/\bI",
	"K",	"k",	"/\bl",	"l",	"W",	"N",	"n",	"~\bO",
	"O",	"o",	"OI",	"oi",	"P",	"p",	"YR",	"2",
	"2",	"SH",	"sh",	"t",	"T",	"t",	"T",	"U",
	"u",	"Y",	"V",	"Y",	"y",	"/\bZ",	"/\bz",	"ZH",
	"ZH",	"zh",	"zh",	"/\b2",	"5",	"5",	"ts",	"w",
	"|",	"||",	"|=",	"!",	"DZ",	"Dz",	"dz",	"LJ",
	"Lj",	"lj",	"NJ",	"Nj",	"nj",	"A",	"a",	"I",
	"i",	"O",	"o",	"U",	"u",	"U",	"u",	"U",
	"u",	"U",	"u",	"U",	"u",	"@",	"A",	"a",
	"A",	"a",	"AE",	"ae",	"/\bG",	"/\bg",	"G",	"g",
	"K",	"k",	"O",	"o",	"O",	"o",	"ZH",	"zh",
	"j",	"DZ",	"Dz",	"dz",	"'\bG",	"'\bg",	"HV",	"W",
	"`\bN",	"`\bn",	"A",	"a",	"'\bAE","'\bae","O",	"o"};

	assert(uc >= 0);
	if ((size_t)uc < sizeof(tab)/sizeof(tab[0]))
		return tab[uc];
	return mchars_uc2str(uc);
}
