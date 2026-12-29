/* $Id: term.c,v 1.297 2026/10/07 15:58:29 schwarze Exp $ */
/*
 * Copyright (c) 2010-2022, 2025, 2026 Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2008, 2009, 2010, 2011 Kristaps Dzonsons <kristaps@bsd.lv>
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
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mandoc.h"
#include "mandoc_aux.h"
#include "out.h"
#include "roff.h"
#include "term.h"
#include "main.h"

static	size_t		 cond_width(const struct termp *, int, int *,
				enum termfont);
static	void		 adjbuf(struct termp_col *, size_t);
static	void		 bufferc(struct termp *, char);
static	void		 encode(struct termp *, const char *, size_t);
static	void		 encode1(struct termp *, int);
static	void		 endline(struct termp *, uint32_t);
static	void		 term_field(struct termp *, size_t, size_t,
				uint32_t *);
static	void		 term_fill(struct termp *, size_t *, size_t *,
			 	int *, size_t);

void
term_setcol(struct termp *p, size_t maxtcol)
{
	if (maxtcol > p->maxtcol) {
		p->tcols = mandoc_recallocarray(p->tcols,
		    p->maxtcol, maxtcol, sizeof(*p->tcols));
		p->maxtcol = maxtcol;
	}
	p->lasttcol = maxtcol - 1;
	p->tcol = p->tcols;
}

void
terminal_free_pages(struct terminal_page *pages, size_t pagesz)
{
	size_t	 i, j;

	for (i = 0; i < pagesz; i++) {
		for (j = 0; j < pages[i].sectionsz; j++)
			free(pages[i].sections[j].name);
		free(pages[i].sections);
	}
	free(pages);
}

void
term_free(struct termp *p)
{
	term_tab_free();
	for (p->tcol = p->tcols; p->tcol < p->tcols + p->maxtcol; p->tcol++)
		free(p->tcol->buf);
	terminal_free_pages(p->pages, p->pagesz);
	free(p->tcols);
	free(p->fontq);
	free(p->colourq);
	free(p);
}

void
term_begin(struct termp *p, term_margin head, term_margin foot,
    const struct roff_meta *arg)
{

	p->headf = head;
	p->footf = foot;
	p->argf = arg;
	(*p->begin)(p);
}

void
term_end(struct termp *p)
{

	(*p->end)(p);
}

/*
 * Flush a chunk of text.  By default, break the output line each time
 * the right margin is reached, and continue output on the next line
 * at the same offset as the chunk itself.  By default, also break the
 * output line at the end of the chunk.  There are many flags modifying
 * this behaviour, see the comments in the body of the function.
 */
void
term_flushln(struct termp *p)
{
	/* Widths in basic units. */
	size_t	 vbl;      /* Whitespace to prepend to the output. */
	size_t	 vbr;      /* Actual visual position of the end of field. */
	size_t	 vfield;   /* Desired visual field width. */
	size_t	 vtarget;  /* Desired visual position of the right margin. */

	/* Bytes. */
	size_t	 ic;       /* Byte index in the input buffer. */
	size_t	 nbr;	   /* Number of bytes to print in this field. */

	/* Conditions. */
	int      silent;   /* Is this a sequence of only control codes? */
	uint32_t cntrl;

	/* By default, assume that things are being printed. */

	silent = 1;
	cntrl = 0;

	/*
	 * Normally, start writing at the left margin, but with the
	 * NOPAD flag, start writing at the current position instead.
	 */

	vbl = (p->flags & TERMP_NOPAD) || p->tcol->offset < p->viscol ?
	    0 : p->tcol->offset - p->viscol;
	if (p->minbl > 0 && vbl < term_len(p, p->minbl))
		vbl = term_len(p, p->minbl);

	if ((p->flags & TERMP_MULTICOL) == 0)
		p->tcol->col = 0;

	/* Loop over output lines. */

	for (;;) {
		vfield = p->tcol->rmargin > p->viscol + vbl ?
		    p->tcol->rmargin - p->viscol - vbl : 0;

		/*
		 * Normally, break the line at the the right margin
		 * of the field, but with the NOBREAK flag, only
		 * break it at the max right margin of the screen,
		 * and with the BRNEVER flag, never break it at all.
		 */

		vtarget = (p->flags & TERMP_NOBREAK) == 0 ? vfield :
		    p->maxrmargin > p->viscol + vbl ?
		    p->maxrmargin - p->viscol - vbl : 0;

		/*
		 * Figure out how much text will fit in the field.
		 * If there is whitespace only, print nothing.
		 */

		term_fill(p, &nbr, &vbr, &silent,
		    p->flags & TERMP_BRNEVER ? SIZE_MAX / 2 : vtarget);
		if (nbr == 0)
			break;

		/*
		 * With the CENTER or RIGHT flag, increase the indentation
		 * to center the text between the left and right margins
		 * or to adjust it to the right margin, respectively.
		 */

		if (vbr < vtarget) {
			if (p->flags & TERMP_CENTER)
				vbl += (vtarget - vbr) / 2;
			else if (p->flags & TERMP_RIGHT)
				vbl += vtarget - vbr;
		}

		/* Finally, print the field content. */

		term_field(p, vbl, nbr, &cntrl);
		if (vbr < vtarget)
			p->tcol->taboff += vbr;
		else
			p->tcol->taboff += vtarget;
		p->tcol->taboff += term_len(p, 1);

		/*
		 * If there is no text left in the field, exit the loop.
		 * If the BRTRSP flag is set, consider trailing
		 * whitespace significant when deciding whether
		 * the field fits or not.
		 */

		for (ic = p->tcol->col; ic < p->tcol->lastcol; ic++) {
			switch (p->tcol->buf[ic]) {
			case '\t':
				if (p->flags & TERMP_BRTRSP)
					vbr = term_tab_next(vbr);
				continue;
			case ' ':
				if (p->flags & TERMP_BRTRSP)
					vbr += term_len(p, 1);
				continue;
			case '\n':
			case ASCII_NBRZW:
			case ASCII_BREAK:
			case ASCII_TABREF:
				continue;
			default:
				break;
			}
			break;
		}
		if (ic == p->tcol->lastcol)
			break;

		/*
		 * At the location of an automatic line break, input
		 * space characters are consumed by the line break.
		 */

		while (p->tcol->col < p->tcol->lastcol &&
		    p->tcol->buf[p->tcol->col] == ' ')
			p->tcol->col++;

		/*
		 * In multi-column mode, leave the rest of the text
		 * in the buffer to be handled by a subsequent
		 * invocation, such that the other columns of the
		 * table can be handled first.
		 * In single-column mode, simply break the line.
		 */

		if (p->flags & TERMP_MULTICOL)
			return;

		endline(p, cntrl);

		/*
		 * Normally, start the next line at the same indentation
		 * as this one, but with the BRIND flag, start it at the
		 * right margin instead.  This is used together with
		 * NOBREAK for the tags in various kinds of tagged lists.
		 */

		vbl = p->flags & TERMP_BRIND ?
		    p->tcol->rmargin : p->tcol->offset;
	}

	/* Reset output state in preparation for the next field. */

	p->col = p->tcol->col = p->tcol->lastcol = 0;
	p->minbl = p->trailspace;
	p->flags &= ~(TERMP_BACKAFTER | TERMP_BACKBEFORE | TERMP_NOPAD);

	/* Multiple columns: don't output the newline. */

	if (p->flags & TERMP_MULTICOL)
		return;

	/* A "silent" run containing only control codes: no newline. */

	if (silent)
		return;

	/*
	 * The HANG flag means that the next field
	 * always follows on the same line.
	 * The NOBREAK flag means that the next field
	 * follows on the same line unless the field was overrun.
	 * Normally, break the line at the end of each field.
	 */

	if ((p->flags & TERMP_HANG) == 0 &&
	    ((p->flags & TERMP_NOBREAK) == 0 ||
	     vbr + term_len(p, p->trailspace) > vfield + term_len(p, 1) / 2))
		endline(p, cntrl);
}

static uint32_t
term_cntrl_bits(enum termfont f)
{
	uint32_t	 bits = 0;

	switch (f) {
	case TERMFONT_BOLD:
		bits |= TERMBIT_SET(TERMBITS_BOLD);
		break;
	case TERMFONT_UNDER:
		bits |= TERMBIT_SET(TERMBITS_UNDER);
		break;
	case TERMFONT_ITALIC:
		bits |= TERMBIT_SET(TERMBITS_ITALIC);
		break;
	case TERMFONT_CR:
		bits |= TERMBIT_SET(TERMBITS_CR);
		break;
	case TERMFONT_BI:
		bits |= TERMBIT_SET(TERMBITS_BI);
		break;
	case TERMFONT_CB:
		bits |= TERMBIT_SET(TERMBITS_CB);
		break;
	case TERMFONT_CI:
		bits |= TERMBIT_SET(TERMBITS_CI);
		break;
	default:
		break;
	}

	return bits;
}

/*
 * Insert control characters, which modify font state and other
 * attributes, into the output stream.  Returns if a control sequence
 * was inserted, which means term_cntrl_close() should be called.
 */
static uint32_t
term_cntrl_open(struct termp *p)
{
	const char	*cp;
	size_t		 sz;
	uint32_t	 bits = 0;

	if (p->url != NULL)
		bits |= TERMBIT_SET(TERMBITS_URL_START);

	if (p->colouri > 0) {
		bits |= TERMBIT_SET(TERMBITS_COLOUR);
		bits |= (uint32_t)p->colourq[p->colouri] & 0xffff;
	}

	bits |= term_cntrl_bits(p->fontq[p->fonti]);

	if (bits > 0) {
		if (p->col + 1 >= p->tcol->maxcols)
			adjbuf(p->tcol, p->col + 1);
		p->tcol->buf[p->col++] = bits;
		p->tcol->lastcol = p->col;
	}

	if (p->url != NULL) {
		sz = strlen(p->url);
		assert(sz > 0);
		/* Allocate space for link and ending. */
		if (p->col + sz + 1 >= p->tcol->maxcols)
			adjbuf(p->tcol, p->col + sz + 1);

		for (cp = p->url; *cp != '\0'; cp++) {
			p->tcol->buf[p->col] = *cp;
			p->tcol->buf[p->col++] |=
			    TERMBIT_SET(TERMBITS_URL);
		}
		p->tcol->lastcol = p->col;
		p->tcol->buf[p->col++] = TERMBIT_SET(TERMBITS_URL_END);
		p->tcol->lastcol = p->col;
	}

	return bits;
}

/*
 * Close out a context opened with term_cntrl_close.  These don't check
 * whether the escapes have been enabled: it's assumed that this will
 * only be called if term_cntrl_open() succeeded.
 */
static void
term_cntrl_close(struct termp *p)
{
	if (p->col + 1 >= p->tcol->maxcols)
		adjbuf(p->tcol, p->col + 1);
	p->tcol->buf[p->col++] = TERMBIT_SET_SINGLE(TERMBITS_SET);
	p->tcol->lastcol = p->col;
}

/*
 * Store the number of input bytes to print in this field in *nbr
 * and their total visual width in basic units in *vbr.
 * If there is only whitespace in the field, both remain zero.
 * The desired visual width of the field is provided by vtarget.
 * If the first word is longer, the field will be overrun.
 */
static void
term_fill(struct termp *p, size_t *nbr, size_t *vbr, int *silent,
    size_t vtarget)
{
	/* Widths in basic units. */
	size_t	 vis;       /* Visual position of the current character. */
	size_t	 vn;        /* Visual position of the next character. */
	size_t	 enw;       /* Width of an EN unit. */
	int	 taboff;    /* Temporary offset for literal tabs. */

	size_t	 ic;        /* Byte index in the input buffer. */
	int	 breakline; /* Break at the end of this word. */
	int	 graph;     /* Last character was non-blank. */
	uint32_t cntrl;     /* Current control code. */
	size_t	 ncntrl;    /* Number of control codes seen. */
	size_t   nseen;     /* Number of characters seen. */

	ncntrl = nseen = 0;
	cntrl = 0;
	*nbr = *vbr = vis = 0;
	breakline = graph = 0;
	taboff = p->tcol->taboff;
	enw = (*p->getwidth)(p, ' ', cntrl);
	vtarget += enw / 2;

	for (ic = p->tcol->col; ic < p->tcol->lastcol; ic++) {
		nseen++;
		/*
		 * Keep track of the current control code.  This may be passed
		 * into the width functions to get the correct width: PS is
		 * variable-width, so it will be different depending upon the
		 * font mode.
		 */
		if (TERMBIT_ACTIVE(p->tcol->buf[ic])) {
			cntrl = p->tcol->buf[ic];
			ncntrl++;
		}

		switch (p->tcol->buf[ic]) {
		case '\b':  /* Escape \o (overstrike) or backspace markup. */
			assert(ic > 0);
			vis -= (*p->getwidth)(p, p->tcol->buf[ic - 1], cntrl);
			continue;

		case ' ':
		case ASCII_BREAK:  /* Escape \: (breakpoint). */
			vn = vis;
			if (p->tcol->buf[ic] == ' ')
				vn += enw;
			/* Can break at the end of a word. */
			if (breakline || vn > vtarget)
				break;
			if (graph) {
				*nbr = ic;
				*vbr = vis;
				graph = 0;
			}
			vis = vn;
			continue;

		case '\n':  /* Escape \p (break at the end of the word). */
			breakline = 1;
			continue;

		case ASCII_HYPH:  /* Breakable hyphen. */
			graph = 1;
			/*
			 * We are about to decide whether to break the
			 * line or not, so we no longer need this hyphen
			 * to be marked as breakable.  Put back a real
			 * hyphen such that we get the correct width.
			 */
			p->tcol->buf[ic] = '-';
			vis += (*p->getwidth)(p, '-', cntrl);
			if (vis > vtarget) {
				ic++;
				break;
			}
			*nbr = ic + 1;
			*vbr = vis;
			continue;

		case ASCII_TABREF:
			taboff = -vis - enw;
			continue;

		default:
			switch (p->tcol->buf[ic]) {
			case '\t':
				if (taboff < 0 && (size_t)-taboff > vis)
					vis = 0;
				else
					vis += taboff;
				vis = term_tab_next(vis);
				vis -= taboff;
				break;
			case ASCII_NBRZW:  /* Non-breakable zero-width. */
				break;
			case ASCII_NBRSP:  /* Non-breakable space. */
				p->tcol->buf[ic] = ' ';
				/* FALLTHROUGH */
			default:  /* Printable character. */
				vis += (*p->getwidth)(p, p->tcol->buf[ic], cntrl);
				break;
			}
			graph = 1;
			if (vis > vtarget && *nbr > 0)
				return;
			continue;
		}
		break;
	}

	/*
	 * If the last word extends to the end of the field without any
	 * trailing whitespace, the loop could not check yet whether it
	 * can remain on this line.  So do the check now.
	 */

	if (graph && (vis <= vtarget || *nbr == 0)) {
		*nbr = ic;
		*vbr = vis;
	}

	/*
	 * If no data was seen, or if there was data in the sequence (and not
	 * entirely control codes), this is no longer a silent run.
	 */

	if (nseen == 0 || nseen != ncntrl)
		*silent = 0;
}

/*
 * Print the contents of one field
 * with an indentation        of  vbl  basic units
 * and an input string length of  nbr  bytes.
 */
static void
term_field(struct termp *p, size_t vbl, size_t nbr, uint32_t *cntrl)
{
	/* Widths in basic units. */
	size_t	 vis;	/* Visual position of the current character. */
	size_t	 vt;	/* Visual position including tab offset. */
	size_t	 dv;	/* Visual width of the current character. */
	int	 taboff; /* Temporary offset for literal tabs. */
	size_t	 ic;	/* Byte position in the input buffer. */

	vis = 0;
	taboff = p->tcol->taboff;
	for (ic = p->tcol->col; ic < nbr; ic++) {
		/*
		 * To avoid the printing of trailing whitespace,
		 * do not print whitespace right away, only count it.
		 */

		switch (p->tcol->buf[ic]) {
		case '\n':
		case ASCII_BREAK:
		case ASCII_NBRZW:
			continue;
		case ASCII_TABREF:
			taboff = -vis - (*p->getwidth)(p, ' ', *cntrl);
			continue;
		case '\t':
		case ' ':
		case ASCII_NBRSP:
			if (p->tcol->buf[ic] == '\t') {
				if (taboff < 0 && (size_t)-taboff > vis)
					vt = 0;
				else
					vt = vis + taboff;
				dv = term_tab_next(vt) - vt;
			} else
				dv = (*p->getwidth)(p, ' ', *cntrl);
			vbl += dv;
			vis += dv;
			continue;
		default:
			break;
		}

		/*
		 * Keep track of the current control code.  This may be passed
		 * into the width functions to get the correct width: PS is
		 * variable-width, so it will be different depending upon the
		 * font mode.
		 */
		if (TERMBIT_ACTIVE(p->tcol->buf[ic]))
			*cntrl = p->tcol->buf[ic];


		/*
		 * We found a non-blank character to print,
		 * so write preceding white space now.
		 */

		if (vbl > 0 && !TERMBIT_ACTIVE(p->tcol->buf[ic])) {
			(*p->advance)(p, vbl);
			vbl = 0;
		}

		/* Print the character and adjust the visual position. */

		(*p->letter)(p, p->tcol->buf[ic]);
		if (p->tcol->buf[ic] == '\b') {
			/*
			 * FIXME: if the overstrike follows a control
			 * character, this will not behave properly.
			 */
			dv = (*p->getwidth)(p, p->tcol->buf[ic - 1], *cntrl);
			p->viscol -= dv;
			vis -= dv;
		} else {
			dv = (*p->getwidth)(p, p->tcol->buf[ic], *cntrl);
			p->viscol += dv;
			vis += dv;
		}
	}
	p->tcol->col = nbr;
}

/*
 * Print the margin character, if one is configured,
 * and end the output line.
 */
static void
endline(struct termp *p, uint32_t cntrl)
{
	if ((p->flags & (TERMP_NEWMC | TERMP_ENDMC)) == TERMP_ENDMC) {
		p->mc = NULL;
		p->flags &= ~TERMP_ENDMC;
	}
	if (p->mc != NULL && p->viscol > 0) {
		/*
		 * This requires special handling.  The terminal driver may
		 * already have a control code set internally.  It must
		 * be temporarily unset, then reset afterward.
		 *
		 * FIXME: get the control code directly from the terminal
		 * driver, so that it doesn't need to be hauled around.
		 *
		 * TODO: URLs?
		 */
		if (TERMBIT_ACTIVE(cntrl))
			(*p->letter)(p, TERMBIT_SET_SINGLE(TERMBITS_SET));

		/*
		 * If the printed text goes off the margin, print the
		 * "mc" value as close to it as possible.
		 */

		if (p->viscol <= p->maxrmargin) {
			(*p->advance)(p, p->maxrmargin - p->viscol);
			(*p->advance)(p, term_len(p, 1));
		}

		p->flags |= TERMP_NOBUF | TERMP_NOSPACE;
		term_word(p, p->mc);
		p->flags &= ~(TERMP_NOBUF | TERMP_NEWMC);
		if (TERMBIT_ACTIVE(cntrl))
			(*p->letter)(p, cntrl);
	}
	(*p->endline)(p, 1);
}

/*
 * A newline only breaks an existing line; it won't assert vertical
 * space.  All data in the output buffer is flushed prior to the newline
 * assertion.
 */
void
term_newln(struct termp *p)
{
	p->flags |= TERMP_NOSPACE;
	if (p->tcol->lastcol || p->viscol)
		term_flushln(p);
	p->tcol->taboff = 0;
}

/*
 * Asserts a vertical space (a full, empty line-break between lines).
 * Note that if used twice, this will cause two blank spaces and so on.
 * All data in the output buffer is flushed prior to the newline
 * assertion.
 */
void
term_vspace(struct termp *p)
{

	term_newln(p);
	if (0 < p->skipvsp)
		p->skipvsp--;
	else
		(*p->endline)(p, 0);
}

/* Swap current and previous font; for \fP and .ft P */
void
term_fontlast(struct termp *p)
{
	enum termfont	 f;

	f = p->fontl;
	p->fontl = p->fontq[p->fonti];
	p->fontq[p->fonti] = f;
}

/* Set font, save current, discard previous; for \f, .ft, and man(7). */
void
term_fontrepl(struct termp *p, enum termfont f)
{
	p->fontl = p->fontq[p->fonti];
	if (p->fontibi && (f == TERMFONT_UNDER || f == TERMFONT_ITALIC))
		f = TERMFONT_BI;
	p->fontq[p->fonti] = f;
}

/* Set font, save previous; for mdoc(7), eqn(7), and tbl(7). */
void
term_fontpush(struct termp *p, enum termfont f)
{
	enum termfont	 fl;

	fl = p->fontq[p->fonti];
	if (++p->fonti == p->fontsz) {
		p->fontsz += 8;
		p->fontq = mandoc_reallocarray(p->fontq,
		    p->fontsz, sizeof(*p->fontq));
	}
	p->fontq[p->fonti] = fl;
	term_fontrepl(p, f);
}

/* Flush to make the saved pointer current again. */
void
term_fontpopq(struct termp *p, int i)
{
	assert(i >= 0);
	if (p->fonti > i)
		p->fonti = i;
}

/* Pop one font off the stack. */
void
term_fontpop(struct termp *p)
{
	assert(p->fonti > 0);
	p->fonti--;
}

/*
 * Transfer ownership of the terminal output's page and section records
 * to the pointer in "pages".  After this, the caller must manage the
 * memory with terminal_free_pages().
 */
void
terminal_detach_pages(void *arg, struct terminal_page **pages,
    size_t *pagesz)
{
	struct termp	*p = arg;

	*pages = p->pages;
	*pagesz = p->pagesz;

	p->pages = NULL;
	p->pagesz = 0;
}

/*
 * Draw a horizontal line until the right margin surrounded by vertical
 * spacing.  This is used to separate multiple manuals when displayed
 * e.g. with "man ls find".
 */
void
terminal_sepline(void *arg)
{
	struct termp	*p = arg;
	const size_t	 sz = term_strlen(p, "\\(em", TERMFONT_NONE);
	size_t		 i;

	term_vspace(p);
	for (i = 0; i < p->defrmargin; i += sz) {
		p->flags |= TERMP_NOSPACE;
		term_word(p, "\\(em");
	}
	term_vspace(p);
}

/*
 * Handle pwords, partial words, which may be either a single word or a
 * phrase that cannot be broken down (such as a literal string).  This
 * handles word styling.
 */
void
term_word(struct termp *p, const char *word)
{
	struct roffsu	 su;
	const char	 nbrsp[2] = { ASCII_NBRSP, 0 };
	const char	*seq;		/* Escape sequence argument. */
	const char	*cp;		/* String to be printed. */
	size_t		 csz;		/* String length in basic units. */
	size_t		 lsz;		/* Line width in basic units. */
	size_t		 ssz;		/* Substring length in bytes. */
	int		 sz;		/* Argument length in bytes. */
	int		 uc;		/* Unicode codepoint number. */
	int		 bu;		/* Width in basic units. */
	enum mandoc_esc	 esc;		/* A pending roff escape. */
	uint32_t	 cntrl = 0;	/* Current control code. */

	if ((p->flags & TERMP_NOBUF) == 0) {
		if ((p->flags & TERMP_NOSPACE) == 0) {
			if ((p->flags & TERMP_KEEP) == 0) {
				bufferc(p, ' ');
				if (p->flags & TERMP_SENTENCE)
					bufferc(p, ' ');
			} else
				bufferc(p, ASCII_NBRSP);
		}
		if (p->flags & TERMP_PREKEEP)
			p->flags |= TERMP_KEEP;
		if (p->flags & TERMP_NONOSPACE)
			p->flags |= TERMP_NOSPACE;
		else
			p->flags &= ~TERMP_NOSPACE;
		p->flags &= ~(TERMP_SENTENCE | TERMP_NONEWLINE);
		p->skipvsp = 0;
	}

	while (*word != '\0') {
		if (cntrl)
			term_cntrl_close(p);
		cntrl = term_cntrl_open(p);
		if (*word != '\\') {
			if (p->flags & TERMP_NBRWORD) {
				if (*word == ' ') {
					encode(p, nbrsp, 1);
					word++;
					continue;
				}
				ssz = strcspn(word, "\\ ");
			} else
				ssz = strcspn(word, "\\");
			encode(p, word, ssz);
			word += (int)ssz;
			continue;
		}

		word++;
		esc = mandoc_escape(&word, &seq, &sz);
		switch (esc) {
		case ESCAPE_UNICODE:
			uc = mchars_num2uc(seq + 1, sz - 1);
			break;
		case ESCAPE_NUMBERED:
			uc = mchars_num2char(seq, sz);
			if (uc >= 0)
				break;
			bufferc(p, ASCII_NBRZW);
			continue;
		case ESCAPE_SPECIAL:
			if (*seq == ':' && sz == 1)
				bufferc(p, ASCII_BREAK);
			else if (p->enc == TERMENC_ASCII) {
				cp = mchars_spec2str(seq, sz, &ssz);
				if (cp != NULL)
					encode(p, cp, ssz);
				else
					bufferc(p, ASCII_NBRZW);
			} else {
				uc = mchars_spec2cp(seq, sz);
				if (uc > 0)
					encode1(p, uc);
				else
					bufferc(p, ASCII_NBRZW);
			}
			continue;
		case ESCAPE_UNDEF:
			uc = *seq;
			break;
		case ESCAPE_FONTCB:
			term_fontrepl(p, TERMFONT_CB);
			continue;
		case ESCAPE_FONTBOLD:
			term_fontrepl(p, TERMFONT_BOLD);
			continue;
		case ESCAPE_FONTITALIC:
			term_fontrepl(p, TERMFONT_ITALIC);
			continue;
		case ESCAPE_FONTCI:
			term_fontrepl(p, TERMFONT_CI);
			continue;
		case ESCAPE_FONTBI:
			term_fontrepl(p, TERMFONT_BI);
			continue;
		case ESCAPE_FONT:
		case ESCAPE_FONTROMAN:
			term_fontrepl(p, TERMFONT_NONE);
			continue;
		case ESCAPE_FONTCR:
			term_fontrepl(p, TERMFONT_CR);
			continue;
		case ESCAPE_FONTPREV:
			term_fontlast(p);
			continue;
		case ESCAPE_BREAK:
			bufferc(p, '\n');
			continue;
		case ESCAPE_NOSPACE:
			if (p->flags & TERMP_BACKAFTER)
				p->flags &= ~TERMP_BACKAFTER;
			else if (*word == '\0')
				p->flags |= (TERMP_NOSPACE | TERMP_NONEWLINE);
			continue;
		case ESCAPE_DEVICE:
			if (p->type == TERMTYPE_PDF)
				encode(p, "pdf", 3);
			else if (p->type == TERMTYPE_PS)
				encode(p, "ps", 2);
			else if (p->enc == TERMENC_ASCII)
				encode(p, "ascii", 5);
			else
				encode(p, "utf8", 4);
			continue;
		case ESCAPE_HORIZ:
			if (p->flags & TERMP_BACKAFTER) {
				p->flags &= ~TERMP_BACKAFTER;
				continue;
			}
			if (*seq == '|') {
				seq++;
				bu = -term_len(p, p->col);
			} else
				bu = 0;
			if (a2roffsu(seq, &su, SCALE_EM) == NULL)
				continue;
			bu += term_hspan(p, &su);
			if (bu >= 0) {
				while (bu > 0) {
					bu -= term_len(p, 1);
					if (p->flags & TERMP_BACKBEFORE)
						p->flags &= ~TERMP_BACKBEFORE;
					else
						bufferc(p, ASCII_NBRSP);
				}
				continue;
			}
			if (p->flags & TERMP_BACKBEFORE) {
				p->flags &= ~TERMP_BACKBEFORE;
				assert(p->col > 1);
				p->col--;
			}
			if (term_len(p, p->col) >= (size_t)(-bu)) {
				p->col -= -bu / term_len(p, 1);
			} else {
				bu += term_len(p, p->col);
				p->col = 0;
				if (p->tcol->offset > (size_t)(-bu)) {
					p->ti += bu;
					p->tcol->offset += bu;
				} else {
					p->ti -= p->tcol->offset;
					p->tcol->offset = 0;
				}
			}
			continue;
		case ESCAPE_HLINE:
			if ((cp = a2roffsu(seq, &su, SCALE_EM)) == NULL)
				continue;
			bu = term_hspan(p, &su);
			if (bu <= 0) {
				if (p->tcol->rmargin <= p->tcol->offset)
					continue;
				lsz = p->tcol->rmargin - p->tcol->offset;
			} else
				lsz = bu;
			if (cp == seq + sz)
				uc = -1;
			else if (*cp == '\\') {
				seq = cp + 1;
				esc = mandoc_escape(&seq, &cp, &sz);
				switch (esc) {
				case ESCAPE_UNICODE:
					uc = mchars_num2uc(cp + 1, sz - 1);
					break;
				case ESCAPE_NUMBERED:
					uc = mchars_num2char(cp, sz);
					break;
				case ESCAPE_SPECIAL:
					uc = mchars_spec2cp(cp, sz);
					break;
				case ESCAPE_UNDEF:
					uc = *seq;
					break;
				default:
					uc = -1;
					break;
				}
			} else
				uc = *cp;
			if (uc < 0x20 || (uc > 0x7E && uc < 0xA0))
				uc = '_';
			if (p->enc == TERMENC_ASCII) {
				cp = ascii_uc2str(uc);
				csz = term_strlen(p, cp, TERMFONT_NONE);
				ssz = strlen(cp);
			} else
				csz = (*p->getwidth)(p, uc, cntrl);
			while (lsz > 0) {
				if (p->enc == TERMENC_ASCII)
					encode(p, cp, ssz);
				else
					encode1(p, uc);
				if (lsz > csz)
					lsz -= csz;
				else
					lsz = 0;
			}
			continue;
		case ESCAPE_SKIPCHAR:
			p->flags |= TERMP_BACKAFTER;
			continue;
		case ESCAPE_OVERSTRIKE:
			cp = seq + sz;
			while (seq < cp) {
				if (*seq == '\\') {
					mandoc_escape(&seq, NULL, NULL);
					continue;
				}
				encode1(p, *seq++);
				if (seq < cp) {
					if (p->flags & TERMP_BACKBEFORE)
						p->flags |= TERMP_BACKAFTER;
					else
						p->flags |= TERMP_BACKBEFORE;
				}
			}
			/* Trim trailing backspace/blank pair. */
			if (p->tcol->lastcol > 2 &&
			    (p->tcol->buf[p->tcol->lastcol - 1] == ' ' ||
			     p->tcol->buf[p->tcol->lastcol - 1] == '\t'))
				p->tcol->lastcol -= 2;
			if (p->col > p->tcol->lastcol)
				p->col = p->tcol->lastcol;
			continue;
		case ESCAPE_IGNORE:
			bufferc(p, ASCII_NBRZW);
			continue;
		default:
			continue;
		}

		/*
		 * Common handling for Unicode and numbered
		 * character escape sequences.
		 */

		if (p->enc == TERMENC_ASCII) {
			cp = ascii_uc2str(uc);
			encode(p, cp, strlen(cp));
		} else {
			if ((uc < 0x20 && uc != 0x09) ||
			    (uc > 0x7E && uc < 0xA0))
				uc = 0xFFFD;
			encode1(p, uc);
		}
	}
	p->flags &= ~TERMP_NBRWORD;
	if (cntrl)
		term_cntrl_close(p);
}

static void
adjbuf(struct termp_col *c, size_t sz)
{
	if (c->maxcols == 0)
		c->maxcols = 1024;
	while (c->maxcols <= sz)
		c->maxcols <<= 2;
	c->buf = mandoc_reallocarray(c->buf, c->maxcols, sizeof(*c->buf));
}

static void
bufferc(struct termp *p, char c)
{
	if (p->flags & TERMP_NOBUF) {
		(*p->letter)(p, c);
		return;
	}
	if (p->col + 1 >= p->tcol->maxcols)
		adjbuf(p->tcol, p->col + 1);
	if (p->tcol->lastcol <= p->col || (c != ' ' && c != ASCII_NBRSP))
		p->tcol->buf[p->col] = c;
	if (p->tcol->lastcol < ++p->col)
		p->tcol->lastcol = p->col;
}

void
term_tab_ref(struct termp *p)
{
	if (p->tcol->lastcol && p->tcol->lastcol <= p->col &&
	    (p->flags & TERMP_NOBUF) == 0)
		bufferc(p, ASCII_TABREF);
}

/*
 * See encode().
 * Do this for a single (probably unicode) value.
 * Does not check for non-decorated glyphs.
 */
static void
encode1(struct termp *p, int c)
{
	if (p->flags & TERMP_NOBUF) {
		(*p->letter)(p, c);
		return;
	}
	if (p->col + 7 >= p->tcol->maxcols)
		adjbuf(p->tcol, p->col + 7);
	if (p->flags & TERMP_BACKBEFORE) {
		if (p->tcol->buf[p->col - 1] == ' ' ||
		    p->tcol->buf[p->col - 1] == '\t')
			p->col--;
		else
			p->tcol->buf[p->col++] = '\b';
		p->flags &= ~TERMP_BACKBEFORE;
	}
	if (p->tcol->lastcol <= p->col || (c != ' ' && c != ASCII_NBRSP))
		p->tcol->buf[p->col] = c;
	if (p->tcol->lastcol < ++p->col)
		p->tcol->lastcol = p->col;
	if (p->flags & TERMP_BACKAFTER) {
		p->flags |= TERMP_BACKBEFORE;
		p->flags &= ~TERMP_BACKAFTER;
	}
}

static void
encode(struct termp *p, const char *word, size_t sz)
{
	size_t		  i;

	if (p->flags & TERMP_NOBUF) {
		for (i = 0; i < sz; i++)
			(*p->letter)(p, word[i]);
		return;
	}

	if (p->col + 2 + (sz * 5) >= p->tcol->maxcols)
		adjbuf(p->tcol, p->col + 2 + (sz * 5));

	for (i = 0; i < sz; i++) {
		if (ASCII_HYPH == word[i] ||
		    isgraph((unsigned char)word[i]))
			encode1(p, word[i]);
		else {
			if (p->tcol->lastcol <= p->col ||
			    (word[i] != ' ' && word[i] != ASCII_NBRSP))
				p->tcol->buf[p->col] = word[i];
			p->col++;

			/*
			 * Postpone the effect of \z while handling
			 * an overstrike sequence from ascii_uc2str().
			 */

			if (word[i] == '\b' &&
			    (p->flags & TERMP_BACKBEFORE)) {
				p->flags &= ~TERMP_BACKBEFORE;
				p->flags |= TERMP_BACKAFTER;
			}
		}
	}
	if (p->tcol->lastcol < p->col)
		p->tcol->lastcol = p->col;
}

void
term_setwidth(struct termp *p, const char *wstr)
{
	struct roffsu	 su;
	int		 iop, width;

	iop = 0;
	width = 0;
	if (wstr != NULL) {
		if (*wstr == '+' || *wstr == '-') {
			for (iop = 1;; wstr++) {
				if (*wstr == '-')
					iop = -iop;
				else if (*wstr != '+')
					break;
			}
		}
		if (a2roffsu(wstr, &su, SCALE_MAX) != NULL)
			width = term_hspan(p, &su);
		else
			iop = 0;
	}
	(*p->setwidth)(p, iop, width);
}

size_t
term_len(const struct termp *p, size_t sz)
{
	return (*p->getwidth)(p, ' ', 0) * sz;
}

/*
 * Get the width of the given character `c` (which may be a control character,
 * in which case it's zero).  Use the given termfont to establish the width.
 * If "skip" is set, return a zero-width lookup and unset the "skip" status.
 * This is used exclusively in term_strlen().
 */
static size_t
cond_width(const struct termp *p, int c, int *skip, enum termfont f)
{
	if (*skip) {
		(*skip) = 0;
		return 0;
	} else
		return (*p->getwidth)(p, c, term_cntrl_bits(f));
}

/*
 * Evaluate the length of the string "cp" from the underlying device (e.g.,
 * using ps_getwidth() indirectly).  Use "f" as the font hint.
 */
size_t
term_strlen(const struct termp *p, const char *cp, enum termfont f)
{
	const char	*seq;		/* Escape sequence argument. */
	const char	*rhs;		/* String to be printed. */

	/* Widths in basic units. */
	size_t		 sz;		/* Return value. */
	size_t		 this_sz;	/* Individual char for overstrike. */
	size_t		 max_sz;	/* Result of overstrike. */

	/* Numbers of bytes. */
	size_t		 rsz;		/* Substring length in bytes. */
	size_t		 i;		/* Byte index in substring. */
	int		 ssz;		/* Argument length in bytes. */
	int		 skip;		/* Number of bytes to skip. */

	int		 uc;		/* Unicode codepoint number. */
	enum mandoc_esc	 esc;		/* Current escape value. */

	static const char rej[] = { '\\', ASCII_NBRSP, ASCII_NBRZW,
		ASCII_BREAK, ASCII_HYPH, ASCII_TABREF, '\0' };

	/*
	 * Account for escaped sequences within string length
	 * calculations.  This follows the logic in term_word() as we
	 * must calculate the width of produced strings.
	 */

	sz = 0;
	skip = 0;
	while (*cp != '\0') {
		rsz = strcspn(cp, rej);
		for (i = 0; i < rsz; i++)
			sz += cond_width(p, *cp++, &skip, f);

		switch (*cp) {
		case '\\':
			cp++;
			rhs = NULL;
			esc = mandoc_escape(&cp, &seq, &ssz);
			/*
			 * TODO: let font changes affect the current state of
			 * our font mode lookup.
			 */
			switch (esc) {
			case ESCAPE_UNICODE:
				uc = mchars_num2uc(seq + 1, ssz - 1);
				break;
			case ESCAPE_NUMBERED:
				uc = mchars_num2char(seq, ssz);
				if (uc < 0)
					continue;
				break;
			case ESCAPE_SPECIAL:
				if (p->enc == TERMENC_ASCII) {
					rhs = mchars_spec2str(seq, ssz, &rsz);
					if (rhs != NULL)
						break;
				} else {
					uc = mchars_spec2cp(seq, ssz);
					if (uc > 0)
						sz += cond_width(p, uc, &skip, f);
				}
				continue;
			case ESCAPE_UNDEF:
				uc = *seq;
				break;
			case ESCAPE_DEVICE:
				if (p->type == TERMTYPE_PDF) {
					rhs = "pdf";
					rsz = 3;
				} else if (p->type == TERMTYPE_PS) {
					rhs = "ps";
					rsz = 2;
				} else if (p->enc == TERMENC_ASCII) {
					rhs = "ascii";
					rsz = 5;
				} else {
					rhs = "utf8";
					rsz = 4;
				}
				break;
			case ESCAPE_SKIPCHAR:
				skip = 1;
				continue;
			case ESCAPE_OVERSTRIKE:
				max_sz = 0;
				rhs = seq + ssz;
				while (seq < rhs) {
					if (*seq == '\\') {
						mandoc_escape(&seq, NULL, NULL);
						continue;
					}
					this_sz = (*p->getwidth)(p, *seq++, 0);
					if (max_sz < this_sz)
						max_sz = this_sz;
				}
				sz += max_sz;
				continue;
			default:
				continue;
			}

			/*
			 * Common handling for Unicode and numbered
			 * character escape sequences.
			 */

			if (rhs == NULL) {
				if (p->enc == TERMENC_ASCII) {
					rhs = ascii_uc2str(uc);
					rsz = strlen(rhs);
				} else {
					if ((uc < 0x20 && uc != 0x09) ||
					    (uc > 0x7E && uc < 0xA0))
						uc = 0xFFFD;
					sz += cond_width(p, uc, &skip, f);
					continue;
				}
			}

			if (skip) {
				skip = 0;
				break;
			}

			/*
			 * Common handling for all escape sequences
			 * printing more than one character.
			 */

			for (i = 0; i < rsz; i++)
				sz += (*p->getwidth)(p, *rhs++, 0);
			break;
		case ASCII_NBRSP:
			sz += cond_width(p, ' ', &skip, f);
			cp++;
			break;
		case ASCII_HYPH:
			sz += cond_width(p, '-', &skip, f);
			cp++;
			break;
		default:
			break;
		}
	}

	return sz;
}

int
term_vspan(const struct termp *p, const struct roffsu *su)
{
	double		 r;
	int		 ri;

	switch (su->unit) {
	case SCALE_BU:
		r = su->scale / 40.0;
		break;
	case SCALE_CM:
		r = su->scale * 6.0 / 2.54;
		break;
	case SCALE_FS:
		r = su->scale * 65536.0 / 40.0;
		break;
	case SCALE_IN:
		r = su->scale * 6.0;
		break;
	case SCALE_MM:
		r = su->scale * 0.006;
		break;
	case SCALE_PC:
		r = su->scale;
		break;
	case SCALE_PT:
		r = su->scale / 12.0;
		break;
	case SCALE_EN:
	case SCALE_EM:
		r = su->scale * 0.6;
		break;
	case SCALE_VS:
		r = su->scale;
		break;
	default:
		abort();
	}
	ri = r > 0.0 ? r + 0.4995 : r - 0.4995;
	return ri < 66 ? ri : 1;
}

/*
 * Convert a scaling width to basic units.
 */
int
term_hspan(const struct termp *p, const struct roffsu *su)
{
	return (*p->hspan)(p, su);
}
