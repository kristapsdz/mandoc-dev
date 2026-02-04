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
#include "term.h"
#include "manconf.h"
#include "main.h"

enum	termesc {
	TERMESC_NONE,
	TERMESC_BS,
	TERMESC_ANSI,
};

static	struct termp	 *ascii_init(enum termenc, const struct manoutput *);
static	int		  ascii_hspan(const struct termp *,
				const struct roffsu *);
static	size_t		  ascii_getwidth(const struct termp *, uint32_t, uint32_t);
static	void		  ascii_advance(struct termp *, size_t);
static	void		  ascii_begin(struct termp *);
static	void		  ascii_end(struct termp *);
static	void		  ascii_endline(struct termp *);
static	void		  ascii_letter(struct termp *, uint32_t);
static	void		  ascii_setwidth(struct termp *, int, size_t);

#if HAVE_WCHAR
static	void		  locale_advance(struct termp *, size_t);
static	void		  locale_endline(struct termp *);
static	void		  locale_letter(struct termp *, uint32_t);
static	size_t		  locale_getwidth(const struct termp *, uint32_t, uint32_t);
#endif

struct	termp_ascii {
	uint32_t	 lcntrl;	/* last-seen control code */
	enum termesc	 esc;		/* escape modes */
	unsigned int	 ansi_opts;
#define TERMESC_ANSI_COLOUR (1u << 1)	/* if ANSI, allow colour escapes */
#define TERMESC_ANSI_OSC8   (1u << 2)	/* if ANSI, allow OSC8 link */
};

static void
put_string(const char *str, int widechar)
{
	if (widechar)
		wprintf(L"%s", str);
	else
		printf("%s", str);
}

static void
put_char(int ch, int widechar)
{
	if (widechar)
		wprintf(L"%lc", ch);
	else
		putchar(ch);
}

/*
 * If the control bit has not been set, run after outputting a
 * non-control character "arg".  Used for seeing whether to decorate the
 * character by emboldening it in non-ANSI mode.  If "wc" is set, use
 * the wide-character stream.
 */
static void
control_post(struct termp *p, uint32_t arg, int wc)
{
	assert(!TERMBIT_ACTIVE(arg));

	/* Don't decorate white-space. */

	if (p->ascii->esc != TERMESC_BS)
		return;
	if (!(arg == ASCII_HYPH || arg > 127 || isgraph(arg)))
		return;

	if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BOLD) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_CB)) {
		put_char('\b', wc);
		put_char(arg, wc);
	}
}

/*
 * If the control bit has not been set, run before outputting a
 * non-control character "arg".  Used for seeing whether to decorate the
 * character by underlining it in non-ANSI mode.  If "wc" is set, use
 * the wide-character stream.
 */
static void
control_pre(struct termp *p, uint32_t arg, int wc)
{
	assert(!TERMBIT_ACTIVE(arg));

	/* Don't decorate white-space. */

	if (p->ascii->esc != TERMESC_BS)
		return;
	if (!(arg == ASCII_HYPH || arg > 127 || isgraph(arg)))
		return;

	if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_UNDER) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_CI) ||
	    TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_ITALIC)) {
		put_char('_', wc);
		put_char('\b', wc);
	}
}

/*
 * If the control bit has been set, set the current control code.  If
 * in ANSI mode, conditionally output proper ANSI sequences.
 */
static void
control_init(struct termp *p, uint32_t arg, int wc)
{
	char	 		 buf[32];
	const struct termp_clr	*clr;

	assert(TERMBIT_ACTIVE(arg));

	if (p->ascii->esc == TERMESC_ANSI) {
		/*
		 * Act upon URL or URL-ending control codes, and don't
		 * propogate them into the last-seen control code, as
		 * they don't change any modes.
		 */
		if (TERMBIT_ISSET(arg, TERMBITS_URL)) {
			if (p->ascii->ansi_opts & TERMESC_ANSI_OSC8)
				put_char((uint32_t)(arg & 0xffff), wc);
			return;
		}
		if (TERMBIT_ISSET(arg, TERMBITS_URL_END)) {
			if (p->ascii->ansi_opts & TERMESC_ANSI_OSC8)
				put_string("\e\\", wc);
			return;
		}

		/* Italics. */

		if (!TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_ITALIC) &&
		    TERMBIT_ISSET(arg, TERMBITS_ITALIC))
			put_string("\e[3m", wc);
		if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_ITALIC) &&
		    !TERMBIT_ISSET(arg, TERMBITS_ITALIC))
			put_string("\e[23m", wc);

		/* Bold-italics. */

		if (!TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) &&
		    TERMBIT_ISSET(arg, TERMBITS_BI))
			put_string("\e[1;3m", wc);
		if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BI) &&
		    !TERMBIT_ISSET(arg, TERMBITS_BI))
			put_string("\e[22;23m", wc);

		/* Bold. */

		if (!TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BOLD) &&
		    TERMBIT_ISSET(arg, TERMBITS_BOLD))
			put_string("\e[1m", wc);
		if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_BOLD) &&
		    !TERMBIT_ISSET(arg, TERMBITS_BOLD))
			put_string("\e[22m", wc);

		/* Underline. */

		if (!TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_UNDER) &&
		    TERMBIT_ISSET(arg, TERMBITS_UNDER))
			put_string("\e[4m", wc);
		if (TERMBIT_ISSET(p->ascii->lcntrl, TERMBITS_UNDER) &&
		    !TERMBIT_ISSET(arg, TERMBITS_UNDER))
			put_string("\e[24m", wc);

		/* Colour. */

		if (p->ascii->ansi_opts & TERMESC_ANSI_COLOUR) {
			if (!TERMBIT_ISSET
			    (p->ascii->lcntrl, TERMBITS_COLOUR) &&
			    TERMBIT_ISSET(arg, TERMBITS_COLOUR)) {
				clr = &p->colourlist[arg & 0xffff];
				if (clr->mode == TERMCMODE_RGB)
					snprintf(buf, sizeof(buf),
					    "\e[38;2;%" PRIu8 ";%"
					    PRIu8 ";%" PRIu8 "m",
					    clr->clr.rgb[0],
					    clr->clr.rgb[1],
					    clr->clr.rgb[2]);
				if (clr->mode == TERMCMODE_ANSI256)
					snprintf(buf, sizeof(buf),
					    "\e[38;5;%" PRIu8 "m",
					    clr->clr.ansi256);
				snprintf(buf, sizeof(buf), "\e[%"
				    PRIu8 "m", clr->clr.ansi);
				put_string(buf, wc);
			}
			if (TERMBIT_ISSET
			    (p->ascii->lcntrl, TERMBITS_COLOUR) &&
			    !TERMBIT_ISSET(arg, TERMBITS_COLOUR)) {
				put_string("\e[39m", wc);
			}
		}

		/* OSC8 link. */

		if (p->ascii->ansi_opts & TERMESC_ANSI_OSC8) {
			if (!TERMBIT_ISSET
			    (p->ascii->lcntrl, TERMBITS_URL_START) &&
			    TERMBIT_ISSET(arg, TERMBITS_URL_START))
				put_string("\e]8;;", wc);
			if (TERMBIT_ISSET
			    (p->ascii->lcntrl, TERMBITS_URL_START) &&
			    !TERMBIT_ISSET(arg, TERMBITS_URL_START))
				put_string("\e]8;;\e\\", wc);
		}
	} else {
		/*
		 * If not an ANSI escape, ignore the URL start and end
		 * bits, as they don't actually set a control sequence.
		 */
		if (TERMBIT_ISSET(arg, TERMBITS_URL) ||
		    TERMBIT_ISSET(arg, TERMBITS_URL_END))
			return;
	}

	/* Set the last-seen control code. */

	p->ascii->lcntrl = arg;
}

static struct termp *
ascii_init(enum termenc enc, const struct manoutput *outopts)
{
#if HAVE_WCHAR
	char		*v;
#endif
	struct termp	*p;

	p = mandoc_calloc(1, sizeof(*p));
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
			p->advance = locale_advance;
			p->endline = locale_endline;
			p->letter = locale_letter;
			p->getwidth = locale_getwidth;
		}
	}
#endif
	p->defrmargin = term_len(p, outopts->width ? outopts->width : 78);
	p->lastrmargin = p->maxrmargin = p->defrmargin;

	if (outopts->indent)
		p->defindent = outopts->indent;
	if (outopts->synopsisonly)
		p->synopsisonly = 1;

	p->ascii->esc = TERMESC_BS;
	if (outopts->encoding != NULL &&
	    strcasecmp(outopts->encoding, "ansi") == 0)
		p->ascii->esc = TERMESC_ANSI;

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
ascii_alloc(const struct manoutput *outopts)
{
	return ascii_init(TERMENC_ASCII, outopts);
}

void *
utf8_alloc(const struct manoutput *outopts)
{
	return ascii_init(TERMENC_UTF8, outopts);
}

void *
locale_alloc(const struct manoutput *outopts)
{
	return ascii_init(TERMENC_LOCALE, outopts);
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
	(*p->endline)(p);
	sz = (*p->getwidth)(p, '-', 0);
	for (i = 0; i < p->defrmargin; i += sz)
		(*p->letter)(p, '-');
	(*p->endline)(p);
	(*p->endline)(p);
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

void
ascii_free(void *arg)
{
	struct termp	*p = (struct termp *)arg;

	free(p->ascii);
	term_free(p);
}

static void
ascii_letter(struct termp *p, uint32_t arg)
{
	if (TERMBIT_ACTIVE(arg)) {
		control_init(p, arg, 0);
		return;
	}
	control_pre(p, arg, 0);
	putchar((int)arg);
	control_post(p, arg, 0);
}

static void
ascii_begin(struct termp *p)
{
	(*p->headf)(p, p->argf);
}

static void
ascii_end(struct termp *p)
{
	(*p->footf)(p, p->argf);
}

static void
ascii_endline(struct termp *p)
{
	p->line++;
	if ((int)p->tcol->offset > p->ti)
		p->tcol->offset -= p->ti;
	else
		p->tcol->offset = 0;
	p->ti = 0;
	p->minbl = 0;
	p->viscol = 0;
	putchar('\n');
}

static void
ascii_advance(struct termp *p, size_t len)
{
	size_t		 dst;	/* Destination column in basic units. */
	size_t		 sz;	/* Width of a space in basic units. */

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
	while (p->viscol + sz / 2 < dst) {
		putchar(' ');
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

#if HAVE_WCHAR
static size_t
locale_getwidth(const struct termp *p, uint32_t c,
    uint32_t cntrl __attribute__((unused)))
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

static void
locale_advance(struct termp *p, size_t len)
{
	size_t		 dst;	/* Destination column in basic units. */
	size_t		 sz;	/* Width of a space in basic units. */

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
	while (p->viscol + sz / 2 < dst) {
		putwchar(L' ');
		p->viscol += sz;
	}
}

static void
locale_endline(struct termp *p)
{
	p->line++;
	if ((int)p->tcol->offset > p->ti)
		p->tcol->offset -= p->ti;
	else 
		p->tcol->offset = 0;
	p->ti = 0;
	p->minbl = 0;
	p->viscol = 0;
	putwchar(L'\n');
}

static void
locale_letter(struct termp *p, uint32_t arg)
{
	if (TERMBIT_ACTIVE(arg)) {
		control_init(p, arg, 1);
		return;
	}
	control_pre(p, arg, 1);
	putwchar((wchar_t)arg);
	control_post(p, arg, 1);
}
#endif
