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
 *
 * Validation module for mdoc(7) syntax trees used by mandoc(1).
 */
#include "config.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mandoc_aux.h"
#include "mandoc.h"
#include "roff.h"
#include "cat.h"
#include "roff_int.h"

void
cat_validate(struct roff_man *catman)
{
	const char	*cp,
			*title = NULL, /* catman title */
			*msec = NULL; /* catman msec */
	size_t		 i,
			 titlesz = 0,
			 msecsz = 0;

	cp = catman->meta.catman;
	assert(cp != NULL);

	for (i = 0; cp[i] != '\0'; i++)
		if (cp[i] == '\n' || cp[i] != ' ')
			break;
	title = &cp[i];

	for ( ; cp[i] != '\0'; i++, titlesz++)
		if (cp[i] == '\n' || cp[i] == '(')
			break;

	if (cp[i] != '\0' && cp[i] == '(') {
		msec = &cp[++i];
		for ( ; cp[i] != '\0'; i++, msecsz++)
			if (cp[i] == '\n' || cp[i] == ')')
				break;
	}

	/*
	 * TODO: from the end of the file, try to read the OS, date,
	 * etc., etc.
	 */

	if (msecsz > 0)
		catman->meta.msec = mandoc_strndup(msec, msecsz);
	if (titlesz > 0)
		catman->meta.title = mandoc_strndup(title, titlesz);
}
