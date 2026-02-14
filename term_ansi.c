/* $Id$ */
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

#include <sys/types.h>

#include <assert.h>
#include <ctype.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mandoc_aux.h"
#include "out.h"
#include "term.h"
#include "roff.h"

/*
 * If `less -R` isn't defined on this machine, then ANSI escapes aren't
 * supported because they would break less(1).  Provide dummy
 * implementations of all ANSI-related functions to reduce binary size.
 */
#if HAVE_LESS_R

/*
 * Map between ANSI colour names and their RGB representations.
 */
static const struct clrnamemap {
	const char		*name;		/* Command line name. */
	uint8_t			 ansi;		/* ANSI code. */
	uint8_t			 ansi256;	/* ANSI code. */
	uint8_t			 rgb[3];	/* RGB code. */
} clrnamemap[] = {
	{ "black",		 30,  0, { 0, 0, 0 } },
	{ "red",		 31,  1, { 170, 0, 0 } },
	{ "green",		 32,  2, { 0, 170, 0 } },
	{ "yellow",		 33,  3, { 170, 85, 0 } },
	{ "blue",		 34,  4, { 0, 0, 170 } },
	{ "magenta",		 35,  5, { 170, 0, 170 } },
	{ "cyan",		 36,  6, { 0, 170, 170 } },
	{ "white",		 37,  7, { 170, 170, 170 } },
	{ "brightblack",	 90,  8, { 85, 85, 85 } },
	{ "brightred",		 91,  9, { 255, 85, 85 } },
	{ "brightgreen",	 92, 10, { 85, 255, 85 } },
	{ "brightyellow",	 93, 11, { 255, 255, 85 } },
	{ "brightblue",	 	 94, 12, { 85, 85, 255 } },
	{ "brightmagenta",	 95, 13, { 255, 85, 255 } },
	{ "brightcyan",	 	 96, 14, { 85, 255, 255 } },
	{ "brightwhite",	 97, 15, { 255, 255, 255 } },
	{ NULL,		 	  0,  0, { 0, 0, 0 } },
};

/*
 * Map between the name of a colourable part (e.g., a section or a flag)
 * and the enumeration value for it.
 */
static const struct clrclsmap {
	const char	*name;	/* Name on the command line. */
	enum termcable 	 type;	/* Internal colourable code. */
} clrclsmap[] = {
	{ "head",	 TERMCABLE_HEAD },
	{ "foot",	 TERMCABLE_FOOT },
	{ "section",	 TERMCABLE_SECTION },
	{ "subsection",	 TERMCABLE_SUBSECTION },
	{ "name",	 TERMCABLE_NAME },
	{ "flag",	 TERMCABLE_FLAG },
	{ "function",	 TERMCABLE_FUNCTION },
	{ "functiontype",TERMCABLE_FUNCTIONTYPE },
	{ "variable",	 TERMCABLE_VARIABLE },
	{ "arg",	 TERMCABLE_ARGUMENT },
	{ "cmd",	 TERMCABLE_COMMAND },
	{ "manpage",	 TERMCABLE_MANPAGE },
	{ NULL,		 0 },
};

static const struct clrroffmap {
	const char	*name;
	enum roff_type	 type;
} clrroffmap[] = {
	{ "root",	 ROFFT_ROOT },
	{ "block",	 ROFFT_BLOCK },
	{ "head",	 ROFFT_HEAD },
	{ "body",	 ROFFT_BODY },
	{ "tail",	 ROFFT_TAIL },
	{ "elem",	 ROFFT_ELEM },
	{ "text",	 ROFFT_TEXT },
	{ "comment",	 ROFFT_COMMENT },
	{ "tbl",	 ROFFT_TBL },
	{ "eqn",	 ROFFT_EQN },
	{ NULL ,	 -1 }
};

/*
 * Instead of pulling in "-lm" by computing the Euclidean distance with
 * sqrt(), just leave off the sqrt() and use the raw multiplicative
 * value.
 */
static uint32_t
rgbdelta(uint32_t r1, uint32_t g1, uint32_t b1, uint32_t r2,
    uint32_t g2, uint32_t b2)
{
	return (r2 - r1) * (r2 - r1) + (b2 - b1) * (b2 - b1) +
	    (g2 - g1) * (g2 - g1);
}

/*
 * Convert an RGB sequence to an ANSI one.
 */
static void
rgbtoansi(struct termp_clr *clr)
{
	size_t	 i;
	uint32_t r, g, b, distance, min_distance = UINT32_MAX;

	r = clr->clr.rgb[0];
	g = clr->clr.rgb[1];
	b = clr->clr.rgb[2];

	clr->mode = TERMCMODE_ANSI;

	for (i = 0; clrnamemap[i].name != NULL; i++) {
		distance = rgbdelta(r, g, b, clrnamemap[i].rgb[0],
		    clrnamemap[i].rgb[1], clrnamemap[i].rgb[2]);
		if (distance < min_distance) {
			min_distance = distance;
			clr->clr.ansi = clrnamemap[i].ansi;
		}
	}
}

/*
 * Convert an RGB sequence into an ANSI256 one.
 */
static void
rgbtoansi256(struct termp_clr *clr)
{
	uint32_t r, g, b;

	r = (uint8_t)(6.0 * (clr->clr.rgb[0] / 256.0));
	g = (uint8_t)(6.0 * (clr->clr.rgb[1] / 256.0));
	b = (uint8_t)(6.0 * (clr->clr.rgb[2] / 256.0));

	assert(r < 6 && g < 6 && b < 6);
	clr->mode = TERMCMODE_ANSI256;
	clr->clr.ansi256 = 16 + (36 * r) + (6 * g) + b;
}

/*
 * Convert an ANSI256 sequence into an ANSI one.
 */
static void
ansi256toansi(struct termp_clr *clr)
{
	uint8_t ansi256 = clr->clr.ansi256, tmpr, tmpg, tmpb;

	/* Inspired by xterm's 256colres.pl */

	clr->mode = TERMCMODE_ANSI;

	if (ansi256 < 8) {
		/* Low-intensity colours from 0--8. */
		clr->clr.ansi = ansi256 + 30;
	} else if (ansi256 < 15) {
		/* High-intensity colours from 8--15. */
		clr->clr.ansi = ansi256 + 90;
	} else if (ansi256 < 232) {
		/* 16x16 colour matrix. */
		ansi256 -= 16;
		tmpr = (ansi256 / 36);
		tmpg = ((ansi256 % 36) / 6);
		tmpb = (ansi256 % 6);
		clr->clr.rgb[0] = tmpr ? tmpr * 40 + 55 : 0;
		clr->clr.rgb[1] = tmpg ? tmpg * 40 + 55 : 0;
		clr->clr.rgb[2] = tmpb ? tmpb * 40 + 55 : 0;
		rgbtoansi(clr);
	} else {
		/* Greyscale. */
		ansi256 -= 232;
	        clr->clr.rgb[0] = clr->clr.rgb[1] = clr->clr.rgb[2] =
		    (ansi256 * 10) + 8;
		rgbtoansi(clr);
	}
}

/*
 * If given, convert the "colours" configuration into a list of which
 * nodes (and which type of nodes) are assigned which colours.  Set this
 * for the termp.
 *
 * The string is composed as follows:
 *    type[.class]?=colour
 *
 * Multiple entries may be separated by a colon.
 */
int
term_ansi_init_colour(struct termp *p, const char *ncp, const char *modestr)
{
	const char	*start, *er, *cp;
	size_t		 i, j, sz;
	struct termp_clr clr;
	char		 r[8], g[8], b[8], ansi256[8];
	enum termcmode	 mode = TERMCMODE_ANSI;

	if (ncp == NULL)
		return 0;

	if (modestr != NULL && strcmp(modestr, "ansi256") == 0)
		mode = TERMCMODE_ANSI256;
	else if (modestr != NULL && strcmp(modestr, "rgb") == 0)
		mode = TERMCMODE_RGB;

	cp = ncp;
	if (*cp == '\0' || strcmp(cp, "auto") == 0) {
		cp = "head=rgb(185;185;185)"
		    ":foot=rgb(125;125;125)"
		    ":flag=rgb(255;85;255)"
		    ":functiontype=rgb(205;85;205)"
		    ":function.head=rgb(225;85;225)"
		    ":function.elem=rgb(225;85;225)"
		    ":variable.body=rgb(225;85;225)"
		    ":arg=rgb(185;65;255)"
		    ":cmd=rgb(185;65;255)"
		    ":function.body=rgb(185;185;185)"
		    ":manpage=rgb(44;200;200)"
		    ":section=rgb(85;255;255)"
		    ":subsection=rgb(44;215;215)";
	}
	while (*cp != '\0') {
		memset(&clr, 0, sizeof(struct termp_clr));
		clr.mode = mode;

		/* Split into the type/class and colour. */

		start = cp;
		while (*cp != '\0' && *cp != '=' && *cp != '.')
			cp++;
		if (*cp == '\0')
			break;

		/*
		 * Begin with the type, e.g., "head".  This is required,
		 * as it defines where the colour will be applied.  If
		 * it's not given, just bail out.
		 */

		assert(*cp == '=' || *cp == '.');
		sz = cp - start;
		for (i = 0; clrclsmap[i].name != NULL; i++)
			if (sz == strlen(clrclsmap[i].name) &&
			    strncmp(start, clrclsmap[i].name, sz) == 0) {
				clr.type = clrclsmap[i].type;
				break;
			}
		if (clrclsmap[i].name == NULL)
			break;

		/*
		 * The class is a little more subtle and maps to the
		 * class of a node.  For example, a section will have a
		 * "head" (the section name) and "body" (the contents).
		 * Elements like flags only have the "elem".  These can
		 * be seen in mandoc -Ttree.  By default, apply the
		 * colour to all classes with -1.
		 */

		clr.cls = -1;
		if (*cp == '.') {
			start = ++cp;
			while (*cp != '\0' && *cp != '=')
				cp++;
			assert(*cp != '\0');
			sz = cp - start;
			clr.cls = -1;
			for (i = 0; clrroffmap[i].name != NULL; i++)
				if (sz == strlen(clrroffmap[i].name) &&
				    strncmp(start, clrroffmap[i].name, sz) == 0) {
					clr.cls = (int)clrroffmap[i].type;
					break;
				}
		}

		/*
		 * Lastly, parse the colour itself.  This can either be
		 * an ANSI code (like "blue") or an RGB value if
		 * formatted as rgb(R;G;B).
		 */

		assert(*cp == '=');
		start = ++cp;
		while (*cp != '\0' && *cp != ':')
			cp++;
		sz = cp - start;

		if (sz > 10 && strncmp(start, "rgb(", 4) == 0) {
			/*
			 * TrueColor RGB statements are rgb(R;G;B) with no
			 * spaces.  The R, G, and B values are between 0 and
			 * 255 inclusive.
			 */

			for (j = 0, i = 4; i < sz && j < sizeof(r); i++, j++) {
				if (start[i] == ';')
					break;
				r[j] = start[i];
			}
			if (j == sizeof(r) || i == sz)
				break;
			r[j] = '\0';
			for (j = 0, ++i; i < sz && j < sizeof(g); i++, j++) {
				if (start[i] == ';')
					break;
				g[j] = start[i];
			}
			if (j == sizeof(g) || i == sz)
				break;
			g[j] = '\0';
			for (j = 0, ++i; i < sz && j < sizeof(b); i++, j++) {
				if (start[i] == ')')
					break;
				b[j] = start[i];
			}
			if (j == sizeof(b) || i == sz)
				break;
			b[j] = '\0';
			clr.clr.rgb[0] = strtonum(r, 0, 255, &er);
			if (er != NULL)
				break;
			clr.clr.rgb[1] = strtonum(g, 0, 255, &er);
			if (er != NULL)
				break;
			clr.clr.rgb[2] = strtonum(b, 0, 255, &er);
			if (er != NULL)
				break;
			i++;

			/* Reduce colourspace. */

			clr.mode = TERMCMODE_RGB;
			if (mode == TERMCMODE_ANSI256)
				rgbtoansi256(&clr);
			else if (mode == TERMCMODE_ANSI)
				rgbtoansi(&clr);
		} else if (sz > 0 && sz < 4 && isdigit((unsigned char)start[0])) {
			/*
			 * ANSI256 identifiers are numbers from 0 to 255,
			 * inclusive.
			 */

			assert(sz < sizeof(ansi256));
			memset(ansi256, 0, sizeof(ansi256));
			strncpy(ansi256, start, sz);
			clr.mode = TERMCMODE_ANSI256;
			clr.clr.ansi256 = strtonum(ansi256, 0, 255, &er);
			if (er != NULL)
				break;

			/* Reduce colourspace. */

			if (mode == TERMCMODE_ANSI)
				ansi256toansi(&clr);
		} else {
			/*
			 * ANSI names are just names and can map into
			 * either the RGB space or ANSI256.
			 */

			for (i = 0; clrnamemap[i].name != NULL; i++)
				if (sz == strlen(clrnamemap[i].name) &&
				    strncmp(start, clrnamemap[i].name, sz) == 0) {
					memcpy(&clr.clr.rgb, &clrnamemap[i].rgb,
					    sizeof(clr.clr.rgb));
					break;
				}
			if (clrnamemap[i].name == NULL)
				break;
			clr.mode = TERMCMODE_ANSI;
			if (mode == TERMCMODE_RGB)
				memcpy(&clr.clr.rgb, &clrnamemap[i].rgb,
				    sizeof(clr.clr.rgb));
			else if (mode == TERMCMODE_ANSI256)
				clr.clr.ansi256 = clrnamemap[i].ansi256;
			else
				clr.clr.ansi = clrnamemap[i].ansi;
		}

		/* Read on to the next specification. */

		if (*cp == ':')
			cp++;

		/* Add the specification to the global list. */

		p->colourlistsz++;
		p->colourlist = mandoc_reallocarray(p->colourlist,
		    p->colourlistsz, sizeof(struct termp_clr));
		p->colourlist[p->colourlistsz - 1] = clr;
	}

	/*
	 * If any colours have been added, enable ANSI escape mode as
	 * well as colours.
	 */

	if (p->colourlistsz > 0) {
		p->coloursz = 8;
		p->colourq = mandoc_reallocarray(NULL, p->coloursz,
		    sizeof(*p->colourq));
		return 1;
	}

	return 0;
}

/* Set colour. */
static void
term_colourpush(struct termp *p, size_t c)
{

	if (++p->colouri == p->coloursz) {
		p->coloursz += 8;
		p->colourq = mandoc_reallocarray(p->colourq,
			p->coloursz, sizeof(*p->colourq));
	}
	p->colourq[p->colouri] = c;
}

/*
 * Query the map of colours, which are connected to a colourable (abstraction
 * of node type, e.g., Sh is section) and roff type.  If a match has been
 * found, set the colour.  Do nothing if there's no map.
 * Return the current colour index.
 */
size_t
term_ansi_colourset(enum termcable type, struct termp *p, int cls)
{
	size_t	 i, sv = p->colouri;

	for (i = 0; i < p->colourlistsz; i++) {
		if (p->colourlist[i].type != type)
			continue;
		if (cls == -1 || /* Wildcard element (e.g., document head) */
		    p->colourlist[i].cls == cls || /* Matching type */
		    (p->colourlist[i].cls == -1 && /* User wildcard request */
		     (cls == ROFFT_HEAD || cls == ROFFT_ELEM))) {
			term_colourpush(p, i);
			return sv;
		}
	}

	return sv;
}

/*
 * Flush to make the saved pointer current again.
 */
void
term_ansi_colourpopq(struct termp *p, int i)
{

	assert(i >= 0);
	if (p->colouri > i)
		p->colouri = i;
}

/*
 * Only allow OSC8 if built into `less`.
 */
#if HAVE_LESS_R_OSC8
int
term_ansi_init_osc8(struct termp *p, int enabled)
{
	return enabled;
}

#else /* HAVE_LESS_R_OSC8 */

int
term_ansi_init_osc8(struct termp *p, int enabled)
{
	return 0;
}

#endif /* !HAVE_LESS_R_OSC8 */

#else /* HAVE_LESS_R */

int
term_ansi_init_colour(struct termp *p, const char *cp, const char *modestr)
{
	return 0;
}

int
term_ansi_init_osc8(struct termp *p, int enabled)
{
	return 0;
}

void
term_ansi_colourset(enum termcable type, struct termp *p, int cls)
{
}

void
term_ansi_colourpopq(struct termp *p, int i)
{
}

#endif /* ! HAVE_LESS_R */
