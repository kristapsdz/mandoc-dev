/*	$Id: main.h,v 1.30 2019/03/03 13:02:11 schwarze Exp $ */
/*
 * Copyright (c) 2009, 2010, 2011 Kristaps Dzonsons <kristaps@bsd.lv>
 * Copyright (c) 2014, 2015, 2019 Ingo Schwarze <schwarze@openbsd.org>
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

struct	roff_meta;
struct	manoutput;
struct	manpage;
struct	manpaths;

struct	terminal_section {
	char			*name;
	size_t			 line;
};

struct	terminal_page {
	const struct roff_meta	*meta;
	size_t			 line;
	struct terminal_section	*sections;
	size_t			 sectionsz;
};

/*
 * Definitions for main.c-visible output device functions, e.g., -Thtml
 * and -Tascii.  Note that ascii_alloc() is named as such in
 * anticipation of latin1_alloc() and so on, all of which map into the
 * terminal output routines with different character settings.
 */

void		 *html_alloc(const struct manoutput *);
void		  html_apropos(void *, const struct manpage *, size_t,
			const struct manpaths *);
void		  html_cat(void *, const struct roff_meta *);
void		  html_mdoc(void *, const struct roff_meta *);
void		  html_man(void *, const struct roff_meta *);
void		  html_reset(void *);
void		  html_free(void *);

void		  tree_mdoc(void *, const struct roff_meta *);
void		  tree_man(void *, const struct roff_meta *);

void		  man_mdoc(void *, const struct roff_meta *);

void		 *locale_alloc(FILE *, const struct manoutput *);
void		 *utf8_alloc(FILE *, const struct manoutput *);
void		 *ascii_alloc(FILE *, const struct manoutput *);
void		  ascii_free(void *);

void		 *pdf_alloc(const struct manoutput *);
void		 *ps_alloc(const struct manoutput *);
void		  pspdf_free(void *);

void		  terminal_apropos(void *, const struct manpage *, size_t,
			const struct manpaths *, const struct manoutput *);
void		  terminal_cat(void *, const struct roff_meta *);
void		  terminal_mdoc(void *, const struct roff_meta *);
void		  terminal_man(void *, const struct roff_meta *);
void		  terminal_sepline(void *);
void		  terminal_detach_pages(void *, struct terminal_page **, size_t *);
void		  terminal_free_pages(struct terminal_page *, size_t);

void		  markdown_apropos(void *, const struct manpage *, size_t,
			const struct manpaths *);
void		  markdown_mdoc(void *, const struct roff_meta *);
