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
 */

/*
 * Should be filled in by mandoc when the pager requests an update to
 * the content (i.e., manpage).
 */
struct libpager_update {
	struct terminal_page	*pages; /* pages */
	size_t			 pagesz; /* number of pages */
	char			*content; /* output content */
	size_t			 contentsz; /* size of content */
	size_t			 width; /* content width */
};

/*
 * Callback to request content from the underlying system.  Returns 0 on
 * success, -1 on fatal error.
 */
typedef int (*libpager_process)(void *ptr, struct libpager_update *);

struct libpager {
	void			*arg;
	size_t			 width_fixed; /* fixed width request (colunms) */
	double			 width_percent; /* percent width request */
	size_t			 width_min; /* if percent width, min (columns >0) */
	size_t			 width_max; /* if percent width, max (columns >0) */
	libpager_process	 process;
};

int libpager_run(const struct libpager *pager, const char *, const char *);
