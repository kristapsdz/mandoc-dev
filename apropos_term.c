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
#include "mansearch.h"
#include "main.h"

void
terminal_apropos(void *arg, const struct manpage *pages, size_t pagesz,
    const struct manpaths *paths)
{
	char		 buf[PATH_MAX];
	const char	*sec, *name;
	struct termp	*p;
	size_t		 i, colouri;

	p = (struct termp *)arg;
	p->tcol->rmargin = p->maxrmargin = p->defrmargin;

	term_begin(p, NULL, NULL, NULL);

	for (i = 0; i < pagesz; i++) {
		p->flags |= TERMP_NOSPACE;
		colouri = p->colouri;

		/* Try to construct a URL if the file is well-formed. */

		if (pages[i].file != NULL &&
		    (sec = strrchr(pages[i].file, '.')) != NULL &&
		    (name = strrchr(pages[i].file, '/')) != NULL &&
		    sec > name) {
			sec++;
			name++;
			/* A section of "10" is invalid. */
			if (pages[i].sec < 10)
				snprintf(buf, sizeof(buf),
					"x-man-pages://%d/%.*s",
					pages[i].sec,
					(int)(sec - name) - 1,
					name);
			else
				snprintf(buf, sizeof(buf),
					"x-man-pages://%.*s",
					(int)(sec - name) - 1,
					name);
			p->url = buf;
		}

		term_ansi_colourset(MDOC_Xr, ROFFT_ELEM, p);
		term_word(p, pages[i].names);
		term_ansi_colourpopq(p, colouri);
		p->url = NULL;

		term_word(p, "\\(en");
		term_word(p, pages[i].output == NULL ? "" : pages[i].output);
		term_newln(p);
	}

	term_end(p);
}

