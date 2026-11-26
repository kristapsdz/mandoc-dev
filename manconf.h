/* $OpenBSD: manconf.h,v 1.7 2018/11/22 11:30:15 schwarze Exp $ */
/*
 * Copyright (c) 2011, 2015, 2017, 2018, 2020, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2011 Kristaps Dzonsons <kristaps@bsd.lv>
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
 * Public interface to man(1) configuration management.
 * For use by the main program and by the formatters.
 */

/* List of unique, absolute paths to manual trees. */

struct	manpaths {
	char	**paths;
	size_t	  sz;
};

/* Data from -O options and man.conf(5) output directives. */

struct	manoutput {
	char	 *includes;
	char	 *man;
	char	 *outfilename;
	char	 *paper;
	char	 *style;
	char	 *colours; /* semantic colour assignments */
	char	 *colourmode; /* colour mode (ansi, ansi256, rgb) */
	char	 *encoding; /* tty escape type (bs, none, ansi) */
	char	 *tag;
	char	 *tagfilename;
	char	 *pagerfoot; /* footer or NULL for default (input) */
	char	 *pagerhead; /* header or NULL for default (none) */
	size_t	  indent; /* body text indent (columns) */
	size_t	  width_visible; /* visible screen space */
	size_t	  width_fixed; /* fixed width request (colunms) */
	double	  width_percent; /* percent width request */
	size_t	  width_min; /* if percent width, min (columns >0) */
	size_t	  width_max; /* if percent width, max (columns >0) */
	int	  fragment;
	int	  manpath; /* show manpath */
	int	  mdoc;
	int	  noval;
	int	  synopsisonly;
	int	  tag_found;
	int	  toc;
	int	  links;
};

struct	manconf {
	char	 		 *dbdir; /* directory of mandoc.db files */
	int			  dbdir_autogen; /* auto-generate dbdir */
	struct manoutput	  output;
	struct manpaths		  manpath;
	struct manpaths		  basepath;
};

void	 manconf_parse(struct manconf *, const char *, char *, char *);
int	 manconf_output(struct manoutput *, const char *, int);
void	 manconf_free(struct manconf *);
void	 manpath_base(struct manpaths *);
#if HAVE_UNVEIL
int	 manpath_unveil(struct manpaths *, int);
#endif
