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
 * Markdown formatter for mdoc(7) used by mandoc(1).
 */
#include "config.h"

#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "markdown.h"
#include "mansearch.h"
#include "main.h"

void
markdown_apropos(void *arg, const struct manpage *pages, size_t pagesz,
    const struct manpaths *paths)
{
	struct markdownp p;
	size_t		 i;

	memset(&p, 0, sizeof(struct markdownp));

	md_rawword(&p, "| Pages | Description |");
	putchar('\n');
	md_rawword(&p, "| ----- | ----------- |");
	putchar('\n');

	for (i = 0; i < pagesz; i++) {
		md_rawword(&p, "| ");
		md_word(&p, pages[i].names);
		md_word(&p, " | ");
		md_word(&p, pages[i].output == NULL ? "" : pages[i].output);
		md_rawword(&p, " |");
		putchar('\n');
	}

	free(p.stack);
}

