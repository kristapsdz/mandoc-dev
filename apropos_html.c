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
 * HTML formatter for apropos(1).
 */
#include "config.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mandoc.h"
#include "mandoc_aux.h"
#include "roff.h"
#include "out.h"
#include "html.h"
#include "manconf.h"
#include "mansearch.h"
#include "main.h"

void
html_apropos(void *arg, const struct manpage *pages, size_t pagesz,
    const struct manpaths *paths)
{
	char		 buf[32], name[PATH_MAX];
	const char	*cp;
	struct html	*h = (struct html *)arg;
	struct tag	*t, *tr, *td;
	char		*label, *section, *stop;
	size_t		 i;

	/* If not a fragment, output a simple header. */

	if ((h->oflags & HTML_FRAGMENT) == 0) {
		print_gen_decls(h);
		print_otag(h, TAG_HTML, "");
		t = print_otag(h, TAG_HEAD, "");
		print_gen_head(h);
		print_otag(h, TAG_TITLE, "");
		print_text(h, "apropos");
		print_tagq(h, t);
		print_otag(h, TAG_BODY, "");
	}

	/* Main block and surrounding ul. */

	t = print_otag(h, TAG_NAV, "c", "apropos");
	print_otag(h, TAG_TABLE, "c", "results");

	for (i = 0; i < pagesz; i++) {
		/*
		 * Extract actual file from result, stripping suffix and
		 * pathname component.
		 */

		if ((cp = strrchr(pages[i].file, '/')) != NULL)
			strlcpy(name, cp + 1, sizeof(name));
		else
			strlcpy(name, pages[i].file, sizeof(name));
		if ((stop = strrchr(name, '.')) != NULL)
			*stop = '\0';

		tr = print_otag(h, TAG_TR, "");

		/* For ARIA: label and section. */

		label = section = NULL;
		if (pages[i].sec < 10) {
			mandoc_asprintf(&label, "%s, section %d", name, pages[i].sec);
			snprintf(buf, sizeof(buf), "%d", pages[i].sec);
			section = buf;
		}

		/* Prepend manpage base, if applicable. */

		td = print_otag(h, TAG_TD, "");
		if (h->base_man1)
			print_otag(h, TAG_A, "chM?", "Xr",
			    name, section, pages[i].ipath < paths->sz ?
			    paths->paths[pages[i].ipath] : NULL,
			    "aria-label", label);
		else
			print_otag(h, TAG_A, "c?", "Xr", "aria-label", label);
		print_text(h, pages[i].names);
		print_tagq(h, td);

		td = print_otag(h, TAG_TD, "");
		print_otag(h, TAG_SPAN, "cr", "Nd", "definition");
		print_text(h, pages[i].output == NULL ? "" : pages[i].output);

		print_tagq(h, tr);
		free(label);
	}

	print_tagq(h, t);

	if ((h->oflags & HTML_FRAGMENT) == 0)
		print_tagq(h, NULL);
}
