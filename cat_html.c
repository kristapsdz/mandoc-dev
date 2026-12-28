/*
 * Copyright (c) 2014-2019, 2021, 2022, 2026 Ingo Schwarze <schwarze@usta.de>
 * Copyright (c) 2011, 2012 Kristaps Dzonsons <kristaps@bsd.lv>
 * Copyright (c) 2022 Anna Vyalkova <cyber@sysrq.in>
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mandoc_aux.h"
#include "mandoc.h"
#include "roff.h"
#include "mdoc.h"
#include "out.h"
#include "html.h"
#include "main.h"

static void
print_cat_head(const struct roff_meta *meta, struct html *h)
{
	char	*cp = NULL;

	print_gen_head(h);

	print_otag(h, TAG_TITLE, "");

	if (meta->arch != NULL && meta->msec != NULL)
		mandoc_asprintf(&cp, "%s(%s) (%s)", meta->title,
		    meta->msec, meta->arch);
	else if (meta->msec != NULL)
		mandoc_asprintf(&cp, "%s(%s)", meta->title, meta->msec);
	else if (meta->arch != NULL)
		mandoc_asprintf(&cp, "%s (%s)", meta->title, meta->arch);
	else if (meta->title != NULL)
		cp = mandoc_strdup(meta->title);

	if (cp != NULL)
		print_text(h, cp);
	free(cp);
}

void
html_cat(void *arg, const struct roff_meta *mdoc)
{
	struct html	*h = arg;
	FILE		*f;
	char		*p = NULL;
	size_t		 sz = 0;
	ssize_t		 len;
	int		 i;
	struct tag	*italic, *bold;
	struct tag	*t;

	f = fmemopen(mdoc->catman, strlen(mdoc->catman), "r");
	if (f == NULL)
		return;

	if ((h->oflags & HTML_FRAGMENT) == 0) {
		print_gen_decls(h);
		print_otag(h, TAG_HTML, "");
		t = print_otag(h, TAG_HEAD, "");
		print_cat_head(mdoc, h);
		print_tagq(h, t);
		print_otag(h, TAG_BODY, "");
	}

	t = print_otag(h, TAG_MAIN, "c", "catman");
	print_otag(h, TAG_PRE, "");

	while ((len = getline(&p, &sz, f)) != -1) {
		bold = italic = NULL;
		for (i = 0; i < len - 1; i++) {
			/*
			 * This means that the catpage is out of state.
			 * Ignore it and keep going (although the
			 * catpage is bogus).
			 */

			if ('\b' == p[i] || '\n' == p[i])
				continue;

			/*
			 * Print a regular character.
			 * Close out any bold/italic scopes.
			 * If we're in back-space mode, make sure we'll
			 * have something to enter when we backspace.
			 */

			if ('\b' != p[i + 1]) {
				if (italic != NULL)
					print_tagq(h, italic);
				if (bold != NULL)
					print_tagq(h, bold);
				italic = bold = NULL;
				print_char(h, p[i]);
				continue;
			} else if (i + 2 >= len)
				continue;

			/* Italic mode. */

			if ('_' == p[i]) {
				if (bold != NULL)
					print_tagq(h, bold);
				if (italic == NULL)
					italic = print_otag(h, TAG_I, "");
				bold = NULL;
				i += 2;
				print_char(h, p[i]);
				continue;
			}

			/*
			 * Handle funny behaviour troff-isms.
			 * These grok'd from the original man2html.c.
			 */

			if (('+' == p[i] && 'o' == p[i + 2]) ||
					('o' == p[i] && '+' == p[i + 2]) ||
					('|' == p[i] && '=' == p[i + 2]) ||
					('=' == p[i] && '|' == p[i + 2]) ||
					('*' == p[i] && '=' == p[i + 2]) ||
					('=' == p[i] && '*' == p[i + 2]) ||
					('*' == p[i] && '|' == p[i + 2]) ||
					('|' == p[i] && '*' == p[i + 2]))  {
				if (italic != NULL)
					print_tagq(h, italic);
				if (bold != NULL)
					print_tagq(h, bold);
				italic = bold = NULL;
				putchar('*');
				i += 2;
				continue;
			} else if (('|' == p[i] && '-' == p[i + 2]) ||
					('-' == p[i] && '|' == p[i + 1]) ||
					('+' == p[i] && '-' == p[i + 1]) ||
					('-' == p[i] && '+' == p[i + 1]) ||
					('+' == p[i] && '|' == p[i + 1]) ||
					('|' == p[i] && '+' == p[i + 1]))  {
				if (italic != NULL)
					print_tagq(h, italic);
				if (bold != NULL)
					print_tagq(h, bold);
				italic = bold = NULL;
				putchar('+');
				i += 2;
				continue;
			}

			/* Bold mode. */

			if (italic != NULL)
				print_tagq(h, italic);
			if (bold == NULL)
				bold = print_otag(h, TAG_B, "");
			italic = NULL;
			i += 2;
			print_char(h, p[i]);
		}

		/*
		 * Clean up the last character.
		 * We can get to a newline; don't print that.
		 */

		if (italic != NULL)
			print_tagq(h, italic);
		if (bold != NULL)
			print_tagq(h, bold);

		if (i == len - 1 && p[i] != '\n')
			print_char(h, p[i]);

		print_char(h, '\n');
	}

	print_tagq(h, NULL);
	free(p);
	fclose(f);
}

