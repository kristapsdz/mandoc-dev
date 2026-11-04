/* $Id$ */
/*
 * Copyright (c) 2026 Kristaps Dzonsons <kristaps@bsd.lv>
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
 *
 * Plain text apropos(1) formatter for ASCII, UTF-8, PostScript, and PDF
 * output.
 */
#include "config.h"

#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "roff.h"
#include "out.h"
#include "term.h"
#include "manconf.h"
#include "mansearch.h"
#include "main.h"

/*
 * Show a specific apropos line for the given "page".
 */
static void
dofile(struct termp *p, const struct manpage *page)
{
	char	 	 buf[PATH_MAX];
	const char	*sec, *name;
	size_t	 	 colouri = p->colouri;

	p->flags |= TERMP_NOSPACE;

	/* Try to construct a URL if the file is well-formed. */

	if (page->file != NULL &&
	    (sec = strrchr(page->file, '.')) != NULL &&
	    (name = strrchr(page->file, '/')) != NULL &&
	    sec > name) {
		sec++;
		name++;
		/* A section of "10" is invalid. */
		if (page->sec < 10)
			snprintf(buf, sizeof(buf),
				"x-man-page://%d/%.*s",
				page->sec,
				(int)(sec - name) - 1,
				name);
		else
			snprintf(buf, sizeof(buf),
				"x-man-page://%.*s",
				(int)(sec - name) - 1,
				name);
		p->url = buf;
	}

	p->tcol->offset = term_len(p, 2);
	p->ti = -p->tcol->offset;

	/* Show the Xr (pages), dash, and descriptions. */

	term_ansi_colourset(MDOC_Xr, ROFFT_ELEM, p);
	term_word(p, page->names);
	term_ansi_colourpopq(p, colouri);
	p->url = NULL;
	term_word(p, "\\(en");
	term_word(p, page->output == NULL ? "" : page->output);
	term_newln(p);

	p->tcol->offset = 0;
	p->ti = 0;
}

void
terminal_apropos(void *arg, const struct manpage *pages, size_t pagesz,
    const struct manpaths *paths, const struct manoutput *output)
{
	struct termp	*p = (struct termp *)arg;
	size_t		 i, j;
	int		 first;

	/* Set margins. */

	p->tcol->rmargin = p->maxrmargin = p->defrmargin;

	term_begin(p, NULL, NULL, NULL);

	/*
	 * If showing manpaths, go path by path.
	 * Otherwise, just show all pages in a row.
	 */

	if (output->manpath) {
		for (i = 0; i < paths->sz; i++) {
			first = 1;
			for (j = 0; j < pagesz; j++) {
				if (pages[j].ipath != i)
					continue;
				if (first) {
					p->flags |= TERMP_NOSPACE;
					term_word(p, paths->paths[i]);
					term_newln(p);
				}
				dofile(p, &pages[j]);
				first = 0;

			}
		}
	} else
		for (i = 0; i < pagesz; i++)
			dofile(p, &pages[i]);

	term_end(p);
}

