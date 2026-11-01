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

struct markdownp {
	char		*stack;
	size_t		 sz;
	size_t		 cur;
	int		 code_blocks;
	int		 list_blocks;
	int		 quote_blocks;
	int		 outcount;
	unsigned int	 outflags;
#define	MD_spc		 (1u << 0)  /* Blank character before next word. */
#define	MD_spc_force	 (1u << 1)  /* Even before trailing punctuation. */
#define	MD_nonl		 (1u << 2)  /* Prevent linebreak in markdown code. */
#define	MD_nl		 (1u << 3)  /* Break markdown code line. */
#define	MD_br		 (1u << 4)  /* Insert an output line break. */
#define	MD_sp		 (1u << 5)  /* Insert a paragraph break. */
#define	MD_Sm		 (1u << 6)  /* Horizontal spacing mode. */
#define	MD_Bk		 (1u << 7)  /* Word keep mode. */
#define	MD_An_split	 (1u << 8)  /* Author mode is "split". */
#define	MD_An_nosplit	 (1u << 9)  /* Author mode is "nosplit". */
	unsigned int	 escflags;
#define	ESC_BOL		 (1u << 0)  /* "#*+-" near the beginning of a line. */
#define	ESC_NUM		 (1u << 1)  /* "." after a leading number. */
#define	ESC_HYP		 (1u << 2)  /* "(" immediately after "]". */
#define	ESC_SQU		 (1u << 4)  /* "]" when "[" is open. */
#define	ESC_FON		 (1u << 5)  /* "*" immediately after unrelated "*". */
#define	ESC_EOL		 (1u << 6)  /* " " at the and of a line. */
};

void		 md_preword(struct markdownp *);
void		 md_rawword(struct markdownp *, const char *);
void		 md_word(struct markdownp *, const char *);
const char	*md_stack(struct markdownp *, char);
void		 md_uri(struct markdownp *, const char *);
