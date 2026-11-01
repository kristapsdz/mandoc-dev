/* $Id: term_ps.c,v 1.97 2026/01/07 08:23:23 schwarze Exp $ */
/*
 * Copyright (c) 2014-2017, 2020, 2025, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2010, 2011 Kristaps Dzonsons <kristaps@bsd.lv>
 * Copyright (c) 2017 Marc Espie <espie@openbsd.org>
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
#if HAVE_ERR
#include <err.h>
#endif
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mandoc_aux.h"
#include "out.h"
#include "roff.h"
#include "term.h"
#include "manconf.h"
#include "main.h"

/* These work the buffer used by the header and footer. */
#define	PS_BUFSLOP	  128

/* Convert PostScript point "x" to an AFM unit. */
#define	PNT2AFM(p, x) \
	(size_t)((double)(x) * (1000.0 / (double)(p)->ps->scale))

/* Convert an AFM unit "x" to a PostScript points */
#define	AFM2PNT(p, x) \
	((double)(x) / (1000.0 / (double)(p)->ps->scale))

struct	font {
	const char	 *name;		/* FontName in AFM */
	int		  variable;	/* 1 if gly, 0 if width */
	union {
#define	MAXCHAR		  	 95	/* total characters we can handle */
		const uint16_t	*gly;	/* WX AFM glyph metrics */
		uint16_t	 width;	/* fixed font width */
	};
};

struct	termp_ps {
	int		  flags;
#define	PS_INLINE	 (1 << 0)	/* we're in a word */
#define	PS_MARGINS	 (1 << 1)	/* we're in the margins */
#define	PS_NEWPAGE	 (1 << 2)	/* new page, no words yet */
	size_t		  pscol;	/* visible column (AFM units) */
	size_t		  lastcol;	/* last column printed */
	size_t	  	  lastcwidth;	/* width of last character */
	size_t		  psrow;	/* visible row (AFM units) */
	size_t		  lastrow;	/* psrow of the previous word */
	char		 *psmarg;	/* margin buf */
	size_t		  psmargsz;	/* margin buf size */
	size_t		  psmargcur;	/* cur index in margin buf */
	enum termfont	  lastf;	/* last set font */
	size_t		  scale;	/* font scaling factor */
	size_t		  pages;	/* number of pages shown */
	size_t		  lineheight;	/* line height (AFM units) */
	size_t		  parheight;	/* paragraph height (AFM units) */
	size_t		  top;		/* body top (AFM units) */
	size_t		  bottom;	/* body bottom (AFM units) */
	const char	 *medianame;	/* for DocumentMedia and PageSize */
	size_t		  height;	/* page height (AFM units */
	size_t		  width;	/* page width (AFM units) */
	size_t		  lastwidth;	/* page width before last ll */
	size_t		  left;		/* body left (AFM units) */
	size_t		  header;	/* head v-pos (AFM units) */
	size_t		  footer;	/* foot v-pos (AFM units) */
	size_t		  pdfbytes;	/* current output byte */
	size_t		  pdflastpg;	/* byte of last page mark */
	size_t		  pdfbody;	/* start of body object */
	size_t		 *pdfobjs;	/* table of object offsets */
	size_t		  pdfobjsz;	/* size of pdfobjs */
	char		 *url;		/* url buffer */
	size_t		  urlpos;	/* position in url buffer */
};

static	int		  ps_hspan(const struct termp *,
				const struct roffsu *);
static	size_t		  ps_getwidth(const struct termp *, uint32_t, uint32_t);
static	void		  ps_advance(struct termp *, size_t);
static	void		  ps_begin(struct termp *);
static	void		  ps_closepage(struct termp *);
static	void		  ps_end(struct termp *);
static	void		  ps_endline(struct termp *, int);
static	void		  ps_growbuf(struct termp *, size_t);
static	void		  ps_letter(struct termp *, uint32_t);
static	void		  ps_pclose(struct termp *);
static	void		  ps_printf(struct termp *, const char *, ...)
				__attribute__((__format__ (__printf__, 2, 3)));
static	void		  ps_putchar(struct termp *, char);
static	void		  ps_setfont(struct termp *, enum termfont);
static	void		  ps_setwidth(struct termp *, int, size_t);
static	struct termp	 *pspdf_alloc(const struct manoutput *, enum termtype);
static	void		  pdf_obj(struct termp *, size_t);

static	const uint16_t font_times_roman[MAXCHAR] = {
	250,
	333,
	408,
	500,
	500,
	833,
	778,
	333,
	333,
	333,
	500,
	564,
	250,
	333,
	250,
	278,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	278,
	278,
	564,
	564,
	564,
	444,
	921,
	722,
	667,
	667,
	722,
	611,
	556,
	722,
	722,
	333,
	389,
	722,
	611,
	889,
	722,
	722,
	556,
	722,
	667,
	556,
	611,
	722,
	722,
	944,
	722,
	722,
	611,
	333,
	278,
	333,
	469,
	500,
	333,
	444,
	500,
	444,
	500,
	444,
	333,
	500,
	500,
	278,
	278,
	500,
	278,
	778,
	500,
	500,
	500,
	500,
	333,
	389,
	278,
	500,
	500,
	722,
	500,
	500,
	444,
	480,
	200,
	480,
	541,
};

static	const uint16_t font_times_bold[MAXCHAR] = {
	250,
	333,
	555,
	500,
	500,
	1000,
	833,
	333,
	333,
	333,
	500,
	570,
	250,
	333,
	250,
	278,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	333,
	333,
	570,
	570,
	570,
	500,
	930,
	722,
	667,
	722,
	722,
	667,
	611,
	778,
	778,
	389,
	500,
	778,
	667,
	944,
	722,
	778,
	611,
	778,
	722,
	556,
	667,
	722,
	722,
	1000,
	722,
	722,
	667,
	333,
	278,
	333,
	581,
	500,
	333,
	500,
	556,
	444,
	556,
	444,
	333,
	500,
	556,
	278,
	333,
	556,
	278,
	833,
	556,
	500,
	556,
	556,
	444,
	389,
	333,
	556,
	500,
	722,
	500,
	500,
	444,
	394,
	220,
	394,
	520,
};

static	const uint16_t font_times_italic[MAXCHAR] = {
	250,
	333,
	420,
	500,
	500,
	833,
	778,
	333,
	333,
	333,
	500,
	675,
	250,
	333,
	250,
	278,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	333,
	333,
	675,
	675,
	675,
	500,
	920,
	611,
	611,
	667,
	722,
	611,
	611,
	722,
	722,
	333,
	444,
	667,
	556,
	833,
	667,
	722,
	611,
	722,
	611,
	500,
	556,
	722,
	611,
	833,
	611,
	556,
	556,
	389,
	278,
	389,
	422,
	500,
	333,
	500,
	500,
	444,
	500,
	444,
	278,
	500,
	500,
	278,
	278,
	444,
	278,
	722,
	500,
	500,
	500,
	500,
	389,
	389,
	278,
	500,
	444,
	667,
	444,
	444,
	389,
	400,
	275,
	400,
	541,
};

static	const uint16_t font_times_bolditalic[MAXCHAR] = {
	250,
	389,
	555,
	500,
	500,
	833,
	778,
	333,
	333,
	333,
	500,
	570,
	250,
	333,
	250,
	278,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	500,
	333,
	333,
	570,
	570,
	570,
	500,
	832,
	667,
	667,
	667,
	722,
	667,
	667,
	722,
	778,
	389,
	500,
	667,
	611,
	889,
	722,
	722,
	611,
	722,
	667,
	556,
	611,
	722,
	667,
	889,
	667,
	611,
	611,
	333,
	278,
	333,
	570,
	500,
	333,
	500,
	500,
	444,
	500,
	444,
	333,
	500,
	556,
	278,
	278,
	500,
	278,
	778,
	556,
	500,
	500,
	500,
	389,
	389,
	278,
	556,
	444,
	667,
	500,
	444,
	389,
	348,
	220,
	348,
	570,
};

/*
 * Define, for the time being, three fonts: bold, oblique/italic, and
 * normal (roman).  The following table hard-codes the font metrics for
 * ASCII, i.e., 32--127.  These are pointers to structs because italic
 * and underline resolves to the same thing (for PS).
 */
static	const struct font fonts[TERMFONT__MAX] = {
	{ "Times-Roman", 1, { font_times_roman } },
	{ "Times-Bold", 1, { font_times_bold } },
	{ "Times-Roman", 1, { font_times_roman } }, /* underline added after the fact */
	{ "Times-Italic", 1, { font_times_italic } },
	{ "Times-BoldItalic", 1, { font_times_bolditalic } },
	{ "Courier", 0, { .width = 600 } },
	{ "Courier-Italic", 0, { .width = 600 } },
	{ "Courier-Bold", 0, { .width = 600 } },
};

void *
pdf_alloc(const struct manoutput *outopts)
{
	return pspdf_alloc(outopts, TERMTYPE_PDF);
}

void *
ps_alloc(const struct manoutput *outopts)
{
	return pspdf_alloc(outopts, TERMTYPE_PS);
}

static struct termp *
pspdf_alloc(const struct manoutput *outopts, enum termtype type)
{
	struct termp	*p;
	unsigned int	 pagex, pagey;
	size_t		 marginx, marginy, lineheight;
	const char	*pp;

	p = mandoc_calloc(1, sizeof(*p));
	p->tcol = p->tcols = mandoc_calloc(1, sizeof(*p->tcol));
	p->maxtcol = 1;
	p->type = type;

	p->enc = TERMENC_ASCII;
	p->fontq = mandoc_reallocarray(NULL,
	    (p->fontsz = 8), sizeof(*p->fontq));
	p->fontq[0] = p->fontl = TERMFONT_NONE;
	p->ps = mandoc_calloc(1, sizeof(*p->ps));

	p->advance = ps_advance;
	p->begin = ps_begin;
	p->end = ps_end;
	p->endline = ps_endline;
	p->hspan = ps_hspan;
	p->letter = ps_letter;
	p->setwidth = ps_setwidth;
	p->getwidth = ps_getwidth;

	/* Default to US letter (millimetres). */

	p->ps->medianame = "Letter";
	pagex = 216;
	pagey = 279;

	/*
	 * The ISO-269 paper sizes can be calculated automatically, but
	 * it would require bringing in -lm for pow() and I'd rather not
	 * do that.  So just do it the easy way for now.  Since this
	 * only happens once, I'm not terribly concerned.
	 */

	pp = outopts->paper;
	if (pp != NULL && strcasecmp(pp, "letter") != 0) {
		if (strcasecmp(pp, "a3") == 0) {
			p->ps->medianame = "A3";
			pagex = 297;
			pagey = 420;
		} else if (strcasecmp(pp, "a4") == 0) {
			p->ps->medianame = "A4";
			pagex = 210;
			pagey = 297;
		} else if (strcasecmp(pp, "a5") == 0) {
			p->ps->medianame = "A5";
			pagex = 148;
			pagey = 210;
		} else if (strcasecmp(pp, "legal") == 0) {
			p->ps->medianame = "Legal";
			pagex = 216;
			pagey = 356;
		} else if (sscanf(pp, "%ux%u", &pagex, &pagey) == 2)
			p->ps->medianame = "CustomSize";
		else
			warnx("%s: Unknown paper", pp);
	}

	/*
	 * This MUST be defined before any PNT2AFM or AFM2PNT
	 * calculations occur.
	 */

	p->ps->scale = 11;

	/* Remember millimetres -> AFM units. */

	pagex = PNT2AFM(p, ((double)pagex * 72.0 / 25.4));
	pagey = PNT2AFM(p, ((double)pagey * 72.0 / 25.4));

	/* Margins are 1/9 the page x and y. */

	marginx = (size_t)((double)pagex / 9.0);
	marginy = (size_t)((double)pagey / 9.0);

	/*
	 * Line-height is 1.25em.  Paragraph height (set later) adjusts
	 * that by 3/5.  This can be fiddled with for optimum look, but
	 * the default font is already rather tall, so adding more space
	 * here really stretches out the page length.
	 */

	lineheight = PNT2AFM(p, ((double)p->ps->scale * 1.25));

	p->ps->width = p->ps->lastwidth = (size_t)pagex;
	p->ps->height = (size_t)pagey;
	p->ps->header = pagey - (marginy / 2) - (lineheight / 2);
	p->ps->top = pagey - marginy;
	p->ps->footer = (marginy / 2) + lineheight;
	p->ps->bottom = marginy;
	p->ps->left = marginx;
	p->ps->lineheight = lineheight;
	p->ps->parheight = (lineheight * 3) / 5;

	/*
	 * Set an indentation of 8 space-widths, which is enough to
	 * offset text, but not enough to overly-narrow the text.
	 */

	p->defindent = 8;

	/*
	 * Instead having the margins be absolutely symmetrical,
	 * slightly pull in from the right margin.  Since most mdoc(7)
	 * and man(7) manuals are indented, this gives a bit more
	 * impression of symmetry.
	 */

	p->maxrmargin = p->defrmargin = pagex - (marginx * 2.2);
	return p;
}

static void
ps_setwidth(struct termp *p, int iop, size_t width)
{
	size_t	 lastwidth;

	lastwidth = p->ps->width;
	if (iop > 0)
		p->ps->width += width;
	else if (iop == 0)
		p->ps->width = width ? width : p->ps->lastwidth;
	else if (p->ps->width > width)
		p->ps->width -= width;
	else
		p->ps->width = 0;
	p->ps->lastwidth = lastwidth;
}

void
pspdf_free(void *arg)
{
	struct termp	*p;

	p = (struct termp *)arg;

	free(p->ps->psmarg);
	free(p->ps->pdfobjs);
	free(p->ps->url);

	free(p->ps);
	term_free(p);
}

static void
ps_printf(struct termp *p, const char *fmt, ...)
{
	va_list		 ap;
	int		 pos, len;

	va_start(ap, fmt);

	/*
	 * If we're running in regular mode, then pipe directly into
	 * vprintf().  If we're processing margins, then push the data
	 * into our growable margin buffer.
	 */

	if ( ! (PS_MARGINS & p->ps->flags)) {
		len = vprintf(fmt, ap);
		va_end(ap);
		p->ps->pdfbytes += len < 0 ? 0 : (size_t)len;
		return;
	}

	/*
	 * XXX: I assume that the in-margin print won't exceed
	 * PS_BUFSLOP (128 bytes), which is reasonable but still an
	 * assumption that will cause pukeage if it's not the case.
	 */

	ps_growbuf(p, PS_BUFSLOP);

	pos = (int)p->ps->psmargcur;
	vsnprintf(&p->ps->psmarg[pos], PS_BUFSLOP, fmt, ap);

	va_end(ap);

	p->ps->psmargcur = strlen(p->ps->psmarg);
}

static void
ps_putchar(struct termp *p, char c)
{
	int		 pos;

	/* See ps_printf(). */

	if ( ! (PS_MARGINS & p->ps->flags)) {
		putchar(c);
		p->ps->pdfbytes++;
		return;
	}

	ps_growbuf(p, 2);

	pos = (int)p->ps->psmargcur++;
	p->ps->psmarg[pos++] = c;
	p->ps->psmarg[pos] = '\0';
}

static void
pdf_obj(struct termp *p, size_t obj)
{

	assert(obj > 0);

	if ((obj - 1) >= p->ps->pdfobjsz) {
		p->ps->pdfobjsz = obj + 128;
		p->ps->pdfobjs = mandoc_reallocarray(p->ps->pdfobjs,
		    p->ps->pdfobjsz, sizeof(size_t));
	}

	p->ps->pdfobjs[(int)obj - 1] = p->ps->pdfbytes;
	ps_printf(p, "%zu 0 obj\n", obj);
}

static void
ps_closepage(struct termp *p)
{
	int		 i;
	size_t		 len, base;

	/*
	 * Close out a page that we've already flushed to output.  In
	 * PostScript, we simply note that the page must be shown.  In
	 * PDF, we must now create the Length, Resource, and Page node
	 * for the page contents.
	 */

	if (p->ps->psmarg && p->ps->psmarg[0])
		ps_printf(p, "%s", p->ps->psmarg);

	if (TERMTYPE_PS != p->type) {
		len = p->ps->pdfbytes - p->ps->pdflastpg;
		base = p->ps->pages * 4 + p->ps->pdfbody;

		ps_printf(p, "endstream\nendobj\n");

		/* Length of content. */
		pdf_obj(p, base + 1);
		ps_printf(p, "%zu\nendobj\n", len);

		/* Resource for content. */
		pdf_obj(p, base + 2);
		ps_printf(p, "<<\n/ProcSet [/PDF /Text]\n");
		ps_printf(p, "/Font <<\n");
		for (i = 0; i < (int)TERMFONT__MAX; i++)
			ps_printf(p, "/F%d %d 0 R\n", i, 3 + i);
		ps_printf(p, ">>\n>>\nendobj\n");

		/* Page node. */
		pdf_obj(p, base + 3);
		ps_printf(p, "<<\n");
		ps_printf(p, "/Type /Page\n");
		ps_printf(p, "/Parent 2 0 R\n");
		ps_printf(p, "/Resources %zu 0 R\n", base + 2);
		ps_printf(p, "/Contents %zu 0 R\n", base);
		ps_printf(p, ">>\nendobj\n");
	} else
		ps_printf(p, "showpage\n");

	p->ps->pages++;
	p->ps->psrow = p->ps->top;
	assert( ! (PS_NEWPAGE & p->ps->flags));
	p->ps->flags |= PS_NEWPAGE;
}

static void
ps_end(struct termp *p)
{
	size_t		 i, xref, base;

	ps_pclose(p);

	/*
	 * At the end of the file, do one last showpage.  This is the
	 * same behaviour as groff(1) and works for multiple pages as
	 * well as just one.
	 */

	if ( ! (PS_NEWPAGE & p->ps->flags)) {
		assert(0 == p->ps->flags);
		ps_closepage(p);
	}

	if (TERMTYPE_PS == p->type) {
		ps_printf(p, "%%%%Trailer\n");
		ps_printf(p, "%%%%Pages: %zu\n", p->ps->pages);
		ps_printf(p, "%%%%EOF\n");
		return;
	}

	pdf_obj(p, 2);
	ps_printf(p, "<<\n/Type /Pages\n");
	ps_printf(p, "/MediaBox [0 0 %zu %zu]\n",
			(size_t)AFM2PNT(p, p->ps->width),
			(size_t)AFM2PNT(p, p->ps->height));

	ps_printf(p, "/Count %zu\n", p->ps->pages);
	ps_printf(p, "/Kids [");

	for (i = 0; i < p->ps->pages; i++)
		ps_printf(p, " %zu 0 R", i * 4 + p->ps->pdfbody + 3);

	base = (p->ps->pages - 1) * 4 + p->ps->pdfbody + 4;

	ps_printf(p, "]\n>>\nendobj\n");
	pdf_obj(p, base);
	ps_printf(p, "<<\n");
	ps_printf(p, "/Type /Catalog\n");
	ps_printf(p, "/Pages 2 0 R\n");
	ps_printf(p, ">>\nendobj\n");
	xref = p->ps->pdfbytes;
	ps_printf(p, "xref\n");
	ps_printf(p, "0 %zu\n", base + 1);
	ps_printf(p, "0000000000 65535 f \n");

	for (i = 0; i < base; i++)
		ps_printf(p, "%.10zu 00000 n \n",
		    p->ps->pdfobjs[(int)i]);

	ps_printf(p, "trailer\n");
	ps_printf(p, "<<\n");
	ps_printf(p, "/Size %zu\n", base + 1);
	ps_printf(p, "/Root %zu 0 R\n", base);
	ps_printf(p, "/Info 1 0 R\n");
	ps_printf(p, ">>\n");
	ps_printf(p, "startxref\n");
	ps_printf(p, "%zu\n", xref);
	ps_printf(p, "%%%%EOF\n");
}

static void
ps_begin(struct termp *p)
{
	size_t		 width, height;
	int		 i;

	/*
	 * Print margins into margin buffer.  Nothing gets output to the
	 * screen yet, so we don't need to initialise the primary state.
	 */

	if (p->ps->psmarg) {
		assert(p->ps->psmargsz);
		p->ps->psmarg[0] = '\0';
	}

	/*p->ps->pdfbytes = 0;*/
	p->ps->psmargcur = 0;
	p->ps->flags = PS_MARGINS;
	p->ps->pscol = p->ps->left;
	p->ps->psrow = p->ps->header;
	p->ps->lastrow = 0; /* impossible row */

	ps_setfont(p, TERMFONT_NONE);

	if (p->headf != NULL) {
		(*p->headf)(p, p->argf);
		(*p->endline)(p, 0);
	}

	p->ps->pscol = p->ps->left;
	p->ps->psrow = p->ps->footer;

	if (p->footf != NULL) {
		(*p->footf)(p, p->argf);
		(*p->endline)(p, 0);
	}

	p->ps->flags &= ~PS_MARGINS;

	assert(p->ps->flags == 0);
	assert(p->ps->psmarg == 0 || p->ps->psmarg[0] != '\0');

	/*
	 * Print header and initialise page state.  Following this,
	 * stuff gets printed to the screen, so make sure we're sane.
	 */

	if (TERMTYPE_PS == p->type) {
		width = AFM2PNT(p, p->ps->width);
		height = AFM2PNT(p, p->ps->height);

		ps_printf(p, "%%!PS-Adobe-3.0\n");
		ps_printf(p, "%%%%DocumentData: Clean7Bit\n");
		ps_printf(p, "%%%%Orientation: Portrait\n");
		ps_printf(p, "%%%%Pages: (atend)\n");
		ps_printf(p, "%%%%PageOrder: Ascend\n");
		ps_printf(p, "%%%%DocumentMedia: man-%s %zu %zu 0 () ()\n",
		    p->ps->medianame, width, height);
		ps_printf(p, "%%%%DocumentNeededResources: font");

		for (i = 0; i < (int)TERMFONT__MAX; i++)
			ps_printf(p, " %s", fonts[i].name);

		ps_printf(p, "\n%%%%DocumentSuppliedResources: "
		    "procset MandocProcs 1.0 0\n");
		ps_printf(p, "%%%%EndComments\n");
		ps_printf(p, "%%%%BeginProlog\n");
		ps_printf(p, "%%%%BeginResource: procset MandocProcs "
		    "10170 10170\n");

		/* The font size is effectively hard-coded for now. */

		ps_printf(p, "/fs %zu def\n", p->ps->scale);
		for (i = 0; i < (int)TERMFONT__MAX; i++)
			ps_printf(p, "/f%d { /%s fs selectfont } def\n",
			    i, fonts[i].name);

		/*
		 * Accepts the syntax of `x y (word) s`.  Permutes the
		 * stack values such that the x and y come first, calls
		 * "moveto" with those, then calls "show" on the word.
		 */

		ps_printf(p, "/s { 3 1 roll moveto show } bind def\n");

		/*
		 * Accepts the syntax of `x (word) c`.  Sets it up so
		 * that the given x value is paired with the current y
		 * value, then moves there and shows the word.
		 */

		ps_printf(p, "/c { exch currentpoint exch pop "
		    "moveto show } bind def\n");

		/*
		 * Like the `s` command, but also prints an underline.
		 * Basically does the same, saving the desired position,
		 * then translates below by a point and draws a line.
		 */

		ps_printf(p, "/us { 3 copy 3 1 roll moveto show 3 1 "
		    "roll 0.2 setlinewidth gsave 0 -1 rmoveto -1 add "
		    "lineto stroke grestore } bind def\n");

		/* Like `c`, but with the added machinery of `s`. */

		ps_printf(p, "/uc { exch currentpoint exch pop 3 copy "
		    "moveto show 0.2 setlinewidth gsave 0 -1 rmoveto "
		    "-1 add lineto stroke grestore pop } bind def\n");

		ps_printf(p, "%%%%EndResource\n");
		ps_printf(p, "%%%%EndProlog\n");
		ps_printf(p, "%%%%BeginSetup\n");
		ps_printf(p, "%%%%BeginFeature: *PageSize %s\n",
		    p->ps->medianame);
		ps_printf(p, "<</PageSize [%zu %zu]>>setpagedevice\n",
		    width, height);
		ps_printf(p, "%%%%EndFeature\n");
		ps_printf(p, "%%%%EndSetup\n");
	} else {
		ps_printf(p, "%%PDF-1.1\n");
		pdf_obj(p, 1);
		ps_printf(p, "<<\n");
		ps_printf(p, ">>\n");
		ps_printf(p, "endobj\n");

		for (i = 0; i < (int)TERMFONT__MAX; i++) {
			pdf_obj(p, (size_t)i + 3);
			ps_printf(p, "<<\n");
			ps_printf(p, "/Type /Font\n");
			ps_printf(p, "/Subtype /Type1\n");
			ps_printf(p, "/Name /F%d\n", i);
			ps_printf(p, "/BaseFont /%s\n", fonts[i].name);
			ps_printf(p, ">>\nendobj\n");
		}
	}

	p->ps->pdfbody = (size_t)TERMFONT__MAX + 3;
	p->ps->pscol = p->ps->left;
	p->ps->psrow = p->ps->top;
	p->ps->flags |= PS_NEWPAGE;
	ps_setfont(p, TERMFONT_NONE);
}

static void
ps_pclose(struct termp *p)
{

	/* Spit out that we're exiting a word context. */

	if (!(p->ps->flags & PS_INLINE))
		return;

	if (p->type != TERMTYPE_PS) {
		ps_printf(p, ") Tj\nET\n");
		/*
		 * Output the string to produce.  If the string should
		 * be underlined, then add an underline stroke beneath
		 * it.
		 */
		if (p->ps->lastf == TERMFONT_UNDER)
			ps_printf(p,
			    "q 1 0 0 1 %.3f %.3f cm\n"
			    "0.7 w 0 0 0 RG\n"
			    "0 -1.4 m %.3f -1.4 l S\n"
			    "Q\n",
			    AFM2PNT(p, p->ps->lastcol),
			    AFM2PNT(p, p->ps->psrow),
			    AFM2PNT(p, p->ps->pscol - p->ps->lastcol));
	} else {
		if (p->ps->psrow == p->ps->lastrow) {
			if (p->ps->lastf == TERMFONT_UNDER)
				ps_printf(p, ")uc\n");
			else
				ps_printf(p, ")c\n");
		} else {
			if (p->ps->lastf == TERMFONT_UNDER)
				ps_printf(p, ")us\n");
			else
				ps_printf(p, ")s\n");
		}
		if (p->ps->urlpos > 0) {
			ps_printf(p, 
			    "[/Rect [%.3f %.3f %.3f %.3f]\n"
			    "/SrcPg 1\n"
			    "/Action << /Subtype /URI /URI (%.*s) >>\n"
			    "/Border [0 0 1]\n"
			    "/Color [.7 0 0]\n"
			    "/Subtype /Link\n"
			    "/ANN pdfmark\n",
			    AFM2PNT(p, p->ps->lastcol),
			    AFM2PNT(p, p->ps->lastrow) - 4.0,
			    AFM2PNT(p, p->ps->pscol),
			    AFM2PNT(p, p->ps->psrow) - 2.0,
			    (int)p->ps->urlpos, p->ps->url);
		}
		if (p->ps->psrow != p->ps->lastrow)
			p->ps->lastrow = p->ps->psrow;
	}

	p->ps->flags &= ~PS_INLINE;
}

static size_t
ps_getfontwidth(enum termfont font, uint32_t c)
{
	if (TERMBIT_ACTIVE(c))
		return 0;

	/* Adjust the character to be in the recognised domain. */

	if (c <= 32 || c - 32 >= MAXCHAR)
		c = 0;
	else
		c -= 32;

	return fonts[(int)font].variable ?
		fonts[(int)font].gly[c] : 
		fonts[(int)font].width;
}

static void
ps_letter(struct termp *p, uint32_t arg)
{
	char	 c;

	if (TERMBIT_ACTIVE(arg)) {
		if (TERMBIT_ISSET(arg, TERMBITS_URL)) {
			p->ps->url = mandoc_realloc(p->ps->url,
			    p->ps->urlpos + 2);
			p->ps->url[p->ps->urlpos++] = arg & 0xffff;
			p->ps->url[p->ps->urlpos] = '\0';
			return;
		}
		if (TERMBIT_ISSET(arg, TERMBITS_URL_END))
			return;
		ps_pclose(p);
		if (TERMBIT_ISSET(arg, TERMBITS_URL_START))
			p->ps->urlpos = 0;
		if (TERMBIT_ISSET(arg, TERMBITS_BI))
			ps_setfont(p, TERMFONT_BI);
		if (TERMBIT_ISSET(arg, TERMBITS_ITALIC))
			ps_setfont(p, TERMFONT_ITALIC);
		if (TERMBIT_ISSET(arg, TERMBITS_UNDER))
			ps_setfont(p, TERMFONT_UNDER);
		if (TERMBIT_ISSET(arg, TERMBITS_BOLD))
			ps_setfont(p, TERMFONT_BOLD);
		if (TERMBIT_ISSET(arg, TERMBITS_CR))
			ps_setfont(p, TERMFONT_CR);
		if (TERMBIT_ISSET(arg, TERMBITS_CB))
			ps_setfont(p, TERMFONT_CB);
		if (TERMBIT_ISSET(arg, TERMBITS_CI))
			ps_setfont(p, TERMFONT_CI);

		if (!(TERMBIT_ISSET(arg, TERMBITS_BI) ||
		      TERMBIT_ISSET(arg, TERMBITS_ITALIC) ||
		      TERMBIT_ISSET(arg, TERMBITS_UNDER) ||
		      TERMBIT_ISSET(arg, TERMBITS_BOLD) ||
		      TERMBIT_ISSET(arg, TERMBITS_CR) ||
		      TERMBIT_ISSET(arg, TERMBITS_CB) ||
		      TERMBIT_ISSET(arg, TERMBITS_CI)))
			ps_setfont(p, TERMFONT_NONE);
		if (!(TERMBIT_ISSET(arg, TERMBITS_URL_START) ||
		      TERMBIT_ISSET(arg, TERMBITS_URL) ||
		      TERMBIT_ISSET(arg, TERMBITS_URL_END)))
			p->ps->urlpos = 0;
		return;
	}

	c = arg >= 128 || arg <= 0 ? '?' : arg;

	/*
	 * If we haven't opened a page context, then output that we're
	 * in a new page and make sure the font is correctly set.
	 */

	if (PS_NEWPAGE & p->ps->flags) {
		if (TERMTYPE_PS == p->type) {
			ps_printf(p, "%%%%Page: %zu %zu\n",
			    p->ps->pages + 1, p->ps->pages + 1);
			ps_printf(p, "f%d\n", (int)p->ps->lastf);
		} else {
			pdf_obj(p, p->ps->pdfbody +
			    p->ps->pages * 4);
			ps_printf(p, "<<\n");
			ps_printf(p, "/Length %zu 0 R\n",
			    p->ps->pdfbody + 1 + p->ps->pages * 4);
			ps_printf(p, ">>\nstream\n");
		}
		p->ps->pdflastpg = p->ps->pdfbytes;
		p->ps->flags &= ~PS_NEWPAGE;
	}

	/*
	 * If we're not in a PostScript "word" context, then open one
	 * now at the current cursor.
	 */

	if (arg == '\b' && p->ps->flags & PS_INLINE) {
		ps_pclose(p);
		p->ps->pscol -= p->ps->lastcwidth;
		return;
	} else if (arg == '\b') {
		p->ps->pscol -= p->ps->lastcwidth;
		return;
	}

	if (!(p->ps->flags & PS_INLINE)) {
		if (TERMTYPE_PS != p->type) {
			ps_printf(p, "BT\n/F%d %zu Tf\n",
			    (int)p->ps->lastf, p->ps->scale);
			ps_printf(p, "%.3f %.3f Td\n(",
			    AFM2PNT(p, p->ps->pscol),
			    AFM2PNT(p, p->ps->psrow));
			p->ps->lastcol = p->ps->pscol;
		} else {
			ps_printf(p, "%.3f", AFM2PNT(p, p->ps->pscol));
			if (p->ps->psrow != p->ps->lastrow)
				ps_printf(p, " %.3f",
				    AFM2PNT(p, p->ps->psrow));
			ps_printf(p, "(");
			p->ps->lastcol = p->ps->pscol;
		}
		p->ps->flags |= PS_INLINE;
	}

	assert(!(p->ps->flags & PS_NEWPAGE));

	/*
	 * We need to escape these characters as per the PostScript
	 * specification.  We would also escape non-graphable characters
	 * (like tabs), but none of them would get to this point and
	 * it's superfluous to abort() on them.
	 */

	switch (c) {
	case '(':
	case ')':
	case '\\':
		ps_putchar(p, '\\');
		break;
	default:
		break;
	}

	if (c <= 32 || c - 32 >= MAXCHAR)
		c = 32;

	ps_putchar(p, (char)c);
	assert(p->ps->lastf < TERMFONT__MAX);
	p->ps->lastcwidth = ps_getfontwidth(p->ps->lastf, c);
	p->ps->pscol += p->ps->lastcwidth;

}

static void
ps_advance(struct termp *p, size_t len)
{

	/*
	 * Advance some spaces.  This can probably be made smarter,
	 * i.e., to have multiple space-separated words in the same
	 * scope, but this is easier:  just close out the current scope
	 * and readjust our column settings.
	 */

	ps_pclose(p);
	p->ps->pscol += len;
	p->viscol += len;
}

static void
ps_endline(struct termp *p, int nline)
{
	size_t	 lineheight;

	/* Close out any open scopes: at eoln. */

	ps_pclose(p);
	p->viscol = 0;
	p->minbl = 0;

	/*
	 * If in the margin, don't try to recalculate the current row.  XXX: if
	 * the column tries to be fancy with multiple lines, this will be ugly.
	 */

	if (p->ps->flags & PS_MARGINS)
		return;

	/* Left-justify. */

	p->ps->pscol = p->ps->left;

	/* If not printing anything, return. */

	if (p->ps->flags & PS_NEWPAGE)
		return;

	/*
	 * Adjust down a line.  If at the page bottom, spit out a showpage and
	 * restart the row.  Set the line height depending on whether we're
	 * between lines or paragraphs.
	 */

	lineheight = nline ? p->ps->lineheight : p->ps->parheight;
	if (p->ps->psrow >= lineheight + p->ps->bottom) {
		p->ps->psrow -= lineheight;
		return;
	}

	ps_closepage(p);

	if ((int)p->tcol->offset > p->ti)
		p->tcol->offset -= p->ti;
	else 
		p->tcol->offset = 0;

	p->ti = 0;
}

static void
ps_setfont(struct termp *p, enum termfont f)
{

	assert(f < TERMFONT__MAX);
	if (p->ps->lastf == f)
		return;
	p->ps->lastf = f;

	/*
	 * If we're still at the top of the page, let the font-setting
	 * be delayed until we actually have stuff to print.
	 */

	if (PS_NEWPAGE & p->ps->flags)
		return;

	if (TERMTYPE_PS == p->type)
		ps_printf(p, "f%d\n", (int)f);
	else
		ps_printf(p, "/F%d %zu Tf\n",
		    (int)f, p->ps->scale);
}

static size_t
ps_getwidth(const struct termp *p, uint32_t c, uint32_t cntrl)
{
	enum termfont	 f = TERMFONT_NONE;

	if (TERMBIT_ACTIVE(c))
		return 0;

	if (TERMBIT_ISSET(cntrl, TERMBITS_BI))
		f =  TERMFONT_BI;
	if (TERMBIT_ISSET(cntrl, TERMBITS_ITALIC))
		f = TERMFONT_ITALIC;
	if (TERMBIT_ISSET(cntrl, TERMBITS_UNDER))
		f = TERMFONT_UNDER;
	if (TERMBIT_ISSET(cntrl, TERMBITS_BOLD))
		f = TERMFONT_BOLD;
	if (TERMBIT_ISSET(cntrl, TERMBITS_CR))
		f = TERMFONT_CR;
	if (TERMBIT_ISSET(cntrl, TERMBITS_CB))
		f = TERMFONT_CB;
	if (TERMBIT_ISSET(cntrl, TERMBITS_CI))
		f = TERMFONT_CI;

	return ps_getfontwidth(f, c);
}

static int
ps_hspan(const struct termp *p, const struct roffsu *su)
{
	double		 r;

	/*
	 * All of these measurements are derived by converting from the
	 * native measurement to AFM units.
	 */
	switch (su->unit) {
	case SCALE_BU:
		/*
		 * Traditionally, the default unit is fixed to the
		 * output media.  So this would refer to the point.  In
		 * mandoc(1), however, we stick to the default terminal
		 * scaling unit so that output is the same regardless
		 * the media.
		 */
		r = PNT2AFM(p, su->scale * 72.0 / 10.0);
		break;
	case SCALE_CM:
		r = PNT2AFM(p, su->scale * 72.0 / 2.54);
		break;
	case SCALE_EM:
		r = su->scale * ps_getfontwidth(TERMFONT_NONE, 109);
		break;
	case SCALE_EN:
		r = su->scale * ps_getfontwidth(TERMFONT_NONE, 109);
		break;
	case SCALE_IN:
		r = PNT2AFM(p, su->scale * 72.0);
		break;
	case SCALE_MM:
		r = su->scale * ps_getfontwidth(TERMFONT_NONE, 109) / 100.0;
		break;
	case SCALE_PC:
		r = PNT2AFM(p, su->scale * 12.0);
		break;
	case SCALE_PT:
		r = PNT2AFM(p, su->scale * 1.0);
		break;
	case SCALE_VS:
		r = su->scale * p->ps->lineheight;
		break;
	default:
		r = su->scale;
		break;
	}
	return r;
}

static void
ps_growbuf(struct termp *p, size_t sz)
{
	if (p->ps->psmargcur + sz <= p->ps->psmargsz)
		return;

	if (sz < PS_BUFSLOP)
		sz = PS_BUFSLOP;

	p->ps->psmargsz += sz;
	p->ps->psmarg = mandoc_realloc(p->ps->psmarg, p->ps->psmargsz);
}
