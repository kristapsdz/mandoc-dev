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
 *
 * Plain text formatter for catpages, used by mandoc(1) for ASCII and
 * UTF-8.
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
 * Output an ANSI escape only if in ANSI escape mode.
 */
static void
terminal_esc(struct termp *p, const char *esc)
{
	if (p->esc == TERMESC_ANSI)
		fputs(esc, p->out);
}

/*
 * Output a single line, either ANSI-encoded or with no encoding at all
 * (backspaces stripped).
 */
static void
terminal_line(struct termp *p, const char *cp, size_t len)
{
	size_t	 i;
	int	 bold = 0,
		 italic = 0;

	for (i = 0; i < len - 1; i++) {
		/*
		 * This means that the catpage is out of state.  Ignore
		 * it and keep going (although the catpage is bogus).
		 */

		if ('\b' == cp[i] || '\n' == cp[i])
			continue;

		/*
		 * Print a regular character.
		 * Close out any bold/italic scopes.
		 * If we're in back-space mode, make sure we'll
		 * have something to enter when we backspace.
		 */

		if ('\b' != cp[i + 1]) {
			if (italic)
				terminal_esc(p, "\033[23m");
			if (bold)
				terminal_esc(p, "\033[22m");
			italic = bold = 0;
			fputc(cp[i], p->out);
			continue;
		} else if (i + 2 >= len)
			continue;

		/* Italic mode. */

		if ('_' == cp[i]) {
			if (bold)
				terminal_esc(p, "\033[22m");
			if (!italic)
				terminal_esc(p, "\033[3m");
			italic = 1;
			bold = 0;
			i += 2;
			fputc(cp[i], p->out);
			continue;
		}

		/*
		 * Handle funny behaviour troff-isms.
		 * These grok'd from the original man2html.c.
		 */

		if (('+' == cp[i] && 'o' == cp[i + 2]) ||
				('o' == cp[i] && '+' == cp[i + 2]) ||
				('|' == cp[i] && '=' == cp[i + 2]) ||
				('=' == cp[i] && '|' == cp[i + 2]) ||
				('*' == cp[i] && '=' == cp[i + 2]) ||
				('=' == cp[i] && '*' == cp[i + 2]) ||
				('*' == cp[i] && '|' == cp[i + 2]) ||
				('|' == cp[i] && '*' == cp[i + 2]))  {
			if (italic)
				terminal_esc(p, "\033[23m");
			if (bold)
				terminal_esc(p, "\033[22m");
			italic = bold = 0;
			fputc('*', p->out);
			i += 2;
			continue;
		} else if (('|' == cp[i] && '-' == cp[i + 2]) ||
				('-' == cp[i] && '|' == cp[i + 1]) ||
				('+' == cp[i] && '-' == cp[i + 1]) ||
				('-' == cp[i] && '+' == cp[i + 1]) ||
				('+' == cp[i] && '|' == cp[i + 1]) ||
				('|' == cp[i] && '+' == cp[i + 1]))  {
			if (italic)
				terminal_esc(p, "\033[23m");
			if (bold)
				terminal_esc(p, "\033[22m");
			italic = bold = 0;
			fputc('+', p->out);
			i += 2;
			continue;
		}

		/* Bold mode. */

		if (italic)
			terminal_esc(p, "\033[23m");
		if (!bold)
			terminal_esc(p, "\033[1m");
		italic = 0;
		bold = 1;
		i += 2;
		fputc(cp[i], p->out);
	}

	/*
	 * Clean up the last character.
	 * We can get to a newline; don't print that.
	 */

	if (italic)
		terminal_esc(p, "\033[23m");
	if (bold)
		terminal_esc(p, "\033[22m");

	if (i == len - 1 && cp[i] != '\n')
		fputc(cp[i], p->out);

	fputc('\n', p->out);
}

/*
 * Handler for -Tascii, -Tlocale, and -Tutf8 for a catman document
 * "parsed" into the "catman" variable.
 * The "arg" must be of type "struct termp *".
 */
void
terminal_cat(void *arg, const struct roff_meta *catman)
{
	struct termp	*p = arg;
	const char	 synb[] = "S\bSY\bYN\bNO\bOP\bPS\bSI\bIS\bS";
	const char	 synr[] = "SYNOPSIS"; /* SYNOPSIS patterns */
	FILE		*stream = NULL; /* input stream */
	char		*line = NULL, /* line being read */
			*cp;
	size_t		 linesz = 0, /* allocated space of line */
			 written;
	ssize_t		 len; /* number of chars read into line */
	int		 lno = 0, /* line number */
			 print = 0; /* whether to print line */

	assert(catman->catman != NULL);

	stream = fmemopen(catman->catman, strlen(catman->catman), "r");
	if (stream == NULL) {
		mandoc_msg(MANDOCERR_FDOPEN, 0, 0, "%s",
		    strerror(errno));
		goto done;
	}

	p->pages = mandoc_recallocarray(p->pages, p->pagesz,
	    p->pagesz + 1, sizeof(struct terminal_page));
	p->pages[p->pagesz].meta = catman;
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
		if (p->esc == TERMESC_BS)
			for ( ; len > 0; len -= written)
				written = fwrite(cp, 1, len, p->out);
		else
			terminal_line(p, cp, len);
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

