/* $Id$ */
/*
 * Copyright (c) 2017, 2018, 2020, 2025 Ingo Schwarze <schwarze@openbsd.org>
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
 */
#include "config.h"

#include <sys/types.h>

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if HAVE_WCHAR
#include <wchar.h>
#endif

#include "mandoc.h"
#include "mandoc_aux.h"
#include "markdown.h"

const char *
md_stack(struct markdownp *p, char c)
{
	switch (c) {
	case '\0':
		break;
	case (char)-1:
		assert(p->cur);
		p->stack[--p->cur] = '\0';
		break;
	default:
		if (p->cur + 1 >= p->sz) {
			p->sz += 8;
			p->stack = mandoc_realloc(p->stack, p->sz);
		}
		p->stack[p->cur] = c;
		p->stack[++p->cur] = '\0';
		break;
	}
	return p->stack == NULL ? "" : p->stack;
}

/*
 * Print a single raw character and maintain certain escape flags.
 */
static void
md_char(struct markdownp *p, unsigned char c)
{
	if (c != '\0') {
		putchar(c);
		if (c == '*')
			p->escflags |= ESC_FON;
		else
			p->escflags &= ~ESC_FON;
		p->outcount++;
	}
	if (c != ']')
		p->escflags &= ~ESC_HYP;
	if (c == ' ' || c == '\t' || c == '>')
		return;
	if (isdigit(c) == 0)
		p->escflags &= ~ESC_NUM;
	else if (p->escflags & ESC_BOL)
		p->escflags |= ESC_NUM;
	p->escflags &= ~ESC_BOL;
}

/*
 * Print a single HTML named character reference.
 */
static void
md_named(struct markdownp *p, const char *s)
{
	printf("&%s;", s);
	p->escflags &= ~(ESC_FON | ESC_EOL);
	p->outcount++;
}

/*
 * Print text and mdoc(7) syntax elements.
 */
void
md_word(struct markdownp *p, const char *s)
{
	const char	*seq, *prevfont, *currfont, *nextfont;
	char		 c;
	int		 bs, sz, uc, breakline;

	/* No spacing before closing delimiters. */
	if (s[0] != '\0' && s[1] == '\0' &&
	    strchr("!),.:;?]", s[0]) != NULL &&
	    (p->outflags & MD_spc_force) == 0)
		p->outflags &= ~MD_spc;

	md_preword(p);

	if (*s == '\0')
		return;

	/* No spacing after opening delimiters. */
	if ((s[0] == '(' || s[0] == '[') && s[1] == '\0')
		p->outflags &= ~MD_spc;

	breakline = 0;
	prevfont = currfont = "";
	while ((c = *s++) != '\0') {
		bs = 0;
		switch(c) {
		case ASCII_NBRSP:
			if (p->code_blocks)
				c = ' ';
			else {
				md_named(p, "nbsp");
				c = '\0';
			}
			break;
		case ASCII_HYPH:
			bs = p->escflags & ESC_BOL && !p->code_blocks;
			c = '-';
			break;
		case ASCII_BREAK:
			continue;
		case '#':
		case '+':
		case '-':
			bs = p->escflags & ESC_BOL && !p->code_blocks;
			break;
		case '(':
			bs = p->escflags & ESC_HYP && !p->code_blocks;
			break;
		case ')':
			bs = p->escflags & ESC_NUM && !p->code_blocks;
			break;
		case '*':
		case '[':
		case '_':
		case '`':
			bs = !p->code_blocks;
			break;
		case '.':
			bs = p->escflags & ESC_NUM && !p->code_blocks;
			break;
		case '<':
			if (p->code_blocks == 0) {
				md_named(p, "lt");
				c = '\0';
			}
			break;
		case '=':
			if (p->escflags & ESC_BOL && !p->code_blocks) {
				md_named(p, "equals");
				c = '\0';
			}
			break;
		case '>':
			if (p->code_blocks == 0) {
				md_named(p, "gt");
				c = '\0';
			}
			break;
		case '\\':
			uc = 0;
			nextfont = NULL;
			switch (mandoc_escape(&s, &seq, &sz)) {
			case ESCAPE_UNICODE:
				uc = mchars_num2uc(seq + 1, sz - 1);
				break;
			case ESCAPE_NUMBERED:
				uc = mchars_num2char(seq, sz);
				break;
			case ESCAPE_SPECIAL:
				uc = mchars_spec2cp(seq, sz);
				break;
			case ESCAPE_UNDEF:
				uc = *seq;
				break;
			case ESCAPE_DEVICE:
				md_rawword(p, "markdown");
				continue;
			case ESCAPE_FONTBOLD:
			case ESCAPE_FONTCB:
				nextfont = "**";
				break;
			case ESCAPE_FONTITALIC:
			case ESCAPE_FONTCI:
				nextfont = "*";
				break;
			case ESCAPE_FONTBI:
				nextfont = "***";
				break;
			case ESCAPE_FONT:
			case ESCAPE_FONTCR:
			case ESCAPE_FONTROMAN:
				nextfont = "";
				break;
			case ESCAPE_FONTPREV:
				nextfont = prevfont;
				break;
			case ESCAPE_BREAK:
				breakline = 1;
				break;
			case ESCAPE_NOSPACE:
			case ESCAPE_SKIPCHAR:
			case ESCAPE_OVERSTRIKE:
				/* XXX not implemented */
				/* FALLTHROUGH */
			case ESCAPE_ERROR:
			default:
				break;
			}
			if (nextfont != NULL && !p->code_blocks) {
				if (*currfont != '\0') {
					p->outflags &= ~MD_spc;
					md_rawword(p, currfont);
				}
				prevfont = currfont;
				currfont = nextfont;
				if (*currfont != '\0') {
					p->outflags &= ~MD_spc;
					md_rawword(p, currfont);
				}
			}
			if (uc) {
				if ((uc < 0x20 && uc != 0x09) ||
				    (uc > 0x7E && uc < 0xA0))
					uc = 0xFFFD;
				/*
				 * Code blocks have pre-formatted
				 * content, so they can't have HTML
				 * entities.  If wprintf() and similar
				 * exist, write directly as UTF-8;
				 * otherwise, fall back to an ASCII
				 * encoding, if possible.
				 */
				if (p->code_blocks) {
#if HAVE_WCHAR
					wprintf(L"%lc", (wchar_t)uc);
					p->outcount++;
#else
					seq = mchars_uc2str(uc);
					fputs(seq, stdout);
					p->outcount += strlen(seq);
#endif /* !HAVE_WCHAR */
				} else {
					printf("&#%d;", uc);
					p->outcount++;
				}
				p->escflags &= ~ESC_FON;
			}
			c = '\0';
			break;
		case ']':
			bs = p->escflags & ESC_SQU && !p->code_blocks;
			p->escflags |= ESC_HYP;
			break;
		default:
			break;
		}
		if (bs)
			putchar('\\');
		md_char(p, c);
		if (breakline &&
		    (*s == '\0' || *s == ' ' || *s == ASCII_NBRSP)) {
			printf("  \n");
			breakline = 0;
			while (*s == ' ' || *s == ASCII_NBRSP)
				s++;
		}
	}
	if (*currfont != '\0') {
		p->outflags &= ~MD_spc;
		md_rawword(p, currfont);
	} else if (s[-2] == ' ')
		p->escflags |= ESC_EOL;
	else
		p->escflags &= ~ESC_EOL;
}

/*
 * Handle vertical and horizontal spacing.
 */
void
md_preword(struct markdownp *p)
{
	const char	*cp;

	/*
	 * If a list block is nested inside a code block or a blockquote,
	 * blank lines for paragraph breaks no longer work; instead,
	 * they terminate the list.  Work around this markdown issue
	 * by using mere line breaks instead.
	 */

	if (p->list_blocks && p->outflags & MD_sp) {
		p->outflags &= ~MD_sp;
		p->outflags |= MD_br;
	}

	/*
	 * End the old line if requested.
	 * Escape whitespace at the end of the markdown line
	 * such that it won't look like an output line break.
	 */

	if (p->outflags & MD_sp)
		putchar('\n');
	else if (p->outflags & MD_br) {
		putchar(' ');
		putchar(' ');
	} else if (p->outflags & MD_nl && p->escflags & ESC_EOL)
		md_named(p, "zwnj");

	/* Start a new line if necessary. */

	if (p->outflags & (MD_nl | MD_br | MD_sp)) {
		putchar('\n');
		for (cp = md_stack(p, '\0'); *cp != '\0'; cp++) {
			putchar(*cp);
			if (*cp == '>')
				putchar(' ');
		}
		p->outflags &= ~(MD_nl | MD_br | MD_sp);
		p->escflags = ESC_BOL;
		p->outcount = 0;

	/* Handle horizontal spacing. */

	} else if (p->outflags & MD_spc) {
		if (p->outflags & MD_Bk)
			fputs("&nbsp;", stdout);
		else
			putchar(' ');
		p->escflags &= ~ESC_FON;
		p->outcount++;
	}

	p->outflags &= ~(MD_spc_force | MD_nonl);
	if (p->outflags & MD_Sm)
		p->outflags |= MD_spc;
	else
		p->outflags &= ~MD_spc;
}

/*
 * Print markdown syntax elements.
 * Can also be used for constant strings when neither escaping
 * nor delimiter handling is required.
 */
void
md_rawword(struct markdownp *p, const char *s)
{
	md_preword(p);

	if (*s == '\0')
		return;

	if (p->escflags & ESC_FON) {
		p->escflags &= ~ESC_FON;
		if (*s == '*' && !p->code_blocks)
			fputs("&zwnj;", stdout);
	}

	while (*s != '\0') {
		switch(*s) {
		case '*':
			if (s[1] == '\0')
				p->escflags |= ESC_FON;
			break;
		case '[':
			p->escflags |= ESC_SQU;
			break;
		case ']':
			p->escflags |= ESC_HYP;
			p->escflags &= ~ESC_SQU;
			break;
		default:
			break;
		}
		md_char(p, *s++);
	}
	if (s[-1] == ' ')
		p->escflags |= ESC_EOL;
	else
		p->escflags &= ~ESC_EOL;
}

void
md_uri(struct markdownp *p, const char *s)
{
	while (*s != '\0') {
		if (strchr("%()<>", *s) != NULL) {
			printf("%%%2.2hhX", *s);
			p->outcount += 3;
		} else {
			putchar(*s);
			p->outcount++;
		}
		s++;
	}
}

