/*
 * Copyright (c) 2010, 2012-2020, 2022, 2025, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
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
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mandoc_aux.h"
#include "mandoc.h"
#include "roff.h"
#include "out.h"
#include "term.h"
#include "main.h"

/*
 * The "arg" must be of type "struct termp *".
 */
void
terminal_cat(void *arg, const struct roff_meta *mdoc)
{
	struct termp	*p = arg;
	const char	 synb[] = "S\bSY\bYN\bNO\bOP\bPS\bSI\bIS\bS";
	const char	 synr[] = "SYNOPSIS"; /* SYNOPSIS patterns */
	FILE		*stream = NULL; /* input stream */
	char		*line = NULL, /* line being read */
			*cp;
	size_t		 linesz = 0; /* allocated space of line */
	ssize_t		 len, /* number of chars read into line */
			 written; /* number of chars writ from line */
	int		 lno = 0, /* line number */
			 print = 0; /* whether to print line */

	assert(mdoc->catman != NULL);

	stream = fmemopen(mdoc->catman, strlen(mdoc->catman), "r");
	if (stream == NULL) {
		mandoc_msg(MANDOCERR_FDOPEN, 0, 0, "%s", strerror(errno));
		goto done;
	}

	p->pages = mandoc_recallocarray(p->pages, p->pagesz,
	    p->pagesz + 1, sizeof(struct terminal_page));
	p->pages[p->pagesz].meta = mdoc;
	p->pages[p->pagesz++].line = p->line;

	while ((len = getline(&line, &linesz, stream)) != -1) {
		lno++;
		cp = line;
		if (p->synopsisonly) {
			if (print) {
				if (!isspace((unsigned char)*cp))
					goto done;
				while (isspace((unsigned char)*cp)) {
					cp++;
					len--;
				}
			} else {
				if (strcmp(cp, synb) == 0 ||
				    strcmp(cp, synr) == 0)
					print = 1;
				continue;
			}
		}
		for (; len > 0; len -= written) {
			written = fwrite(cp, 1, len, p->out);
			if (written == -1) {
				mandoc_msg(MANDOCERR_WRITE, 0, 0,
				    "%s", strerror(errno));
				goto done;
			}
		}
	}

	if (ferror(stream))
		mandoc_msg(MANDOCERR_GETLINE, lno, 0, "%s",
		    strerror(errno));

done:
	p->line += lno;
	free(line);
	if (stream != NULL)
		fclose(stream);
}

