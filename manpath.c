/* $Id: manpath.c,v 1.49 2026/08/17 12:57:39 schwarze Exp $ */
/*
 * Copyright (c) 2011, 2014, 2015, 2017-2021, 2026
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
 */
#include "config.h"

#include <sys/types.h>
#include <sys/stat.h>

#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mandoc_aux.h"
#include "mandoc.h"
#include "manconf.h"

static	void	 manconf_file(struct manconf *, const char *, int);
static	void	 manconf_dbdir(struct manconf *, const char *);
static	void	 manpath_add(struct manpaths *, const char *, char);
static	void	 manpath_parseline(struct manpaths *, char *, char);

enum  manconfttok {
	MANCONF_TTOKEN_manpath,
	MANCONF_TTOKEN_output,
	MANCONF_TTOKEN_dbdir,
	MANCONF_TTOKEN__MAX
};

static	const char *manconfttoks[MANCONF_TTOKEN__MAX] = {
	"manpath",
	"output",
	"dbdir",
};

enum  manconftok {
	/* Tokens requiring an argument. */
	MANCONF_TOKEN_includes = 0,
	MANCONF_TOKEN_man,
	MANCONF_TOKEN_paper,
	MANCONF_TOKEN_style,
	MANCONF_TOKEN_indent,
	MANCONF_TOKEN_width,
	MANCONF_TOKEN_pagerhead,
	MANCONF_TOKEN_pagerfoot,
	MANCONF_TOKEN_outfilename,
	MANCONF_TOKEN_tagfilename,
	MANCONF_TOKEN_colourmode,
	MANCONF_TOKEN_encoding,
	/* Token taking an optional argument. */
#define MANCONF_TOKEN_ARGS_OPT MANCONF_TOKEN_tag
	MANCONF_TOKEN_tag,
	MANCONF_TOKEN_colours,
#define MANCONF_TOKEN_ARGS_FLAG MANCONF_TOKEN_colours
	/* Tokens not taking arguments. */
	MANCONF_TOKEN_manpath,
	MANCONF_TOKEN_fragment,
	MANCONF_TOKEN_noval,
	MANCONF_TOKEN_toc,
	MANCONF_TOKEN_links,
	MANCONF_TOKEN_pagernomarginalia,
	MANCONF_TOKEN__MAX
};

/*
 * Parse from the configuration file "file" (which is set to the default
 * configuration path if NULL) into "conf". If "pend" is not NULL, it
 * overrides the manpath given in the file; if "pbeg" is not NULL, it's
 * prepended to the parsed manpath.
 */
void
manconf_parse(struct manconf *conf, const char *file, char *pend,
    char *pbeg)
{
	const char	*penv, *cp;
	size_t		 len;
	int		 use_path_from_file = 1; /* use conf manpath */

	/* Start with default database directory. */

	manconf_dbdir(conf, DBDIR_DEFAULT);
	if (conf->dbdir != NULL &&
	    strcmp(DBDIR_AUTOGENERATE_DEFAULT, "1") == 0)
		conf->dbdir_autogen = 1;

	/* 
	 * Provide some defaults for colour management: if this is a virtual
	 * terminal without RGB support, default to using ANSI.
	 */

	if ((cp = getenv("TERM")) != NULL) {
		if (strcmp(cp, "vt220") == 0 ||
		    strcmp(cp, "vt110") == 0) {
			free(conf->output.colourmode);
			conf->output.colourmode = mandoc_strdup("ansi");
		}
	}

	/* Always prepend -m. */

	manpath_parseline(&conf->manpath, pbeg, 'm');
	pbeg = NULL;

	if (pend != NULL && *pend != '\0') {
		/* If -M is given, it overrides everything else. */
		manpath_parseline(&conf->manpath, pend, 'M');
		use_path_from_file = 0;
		pend = NULL;
	} else if ((penv = getenv("MANPATH")) == NULL || *penv == '\0') {
		/* No MANPATH; use man.conf(5) only. */
		pend = NULL;
	} else if (*penv == ':') {
		/* Prepend man.conf(5) to MANPATH. */
		pend = mandoc_strdup(penv + 1);
	} else if ((cp = strstr(penv, "::")) != NULL) {
		/* Insert man.conf(5) into MANPATH. */
		pbeg = mandoc_strndup(penv, cp - penv);
		pend = mandoc_strdup(cp + 2);
	} else {
		len = strlen(penv);
		pbeg = mandoc_strdup(penv);
		pend = NULL;
		if (pbeg[len - 1] == ':') /* Append man.conf(5) to MANPATH. */
			pbeg[len - 1] = '\0';
		else	/* MANPATH overrides man.conf(5) completely. */
			use_path_from_file = 0;
	}

	manpath_parseline(&conf->manpath, pbeg, '\0');

	if (file == NULL)
		file = MAN_CONF_FILE;
	manconf_file(conf, file, use_path_from_file);

	/* Allow environment to override colour/link configuration. */

	if (getenv("NO_COLOR") != NULL) {
		free(conf->output.colourmode);
		conf->output.colourmode = mandoc_strdup("none");
	}

	if (getenv("NO_HYPERLINKS") != NULL)
		conf->output.links = 0;

	manpath_parseline(&conf->manpath, pend, '\0');

	free(pbeg);
	free(pend);
}

void
manpath_base(struct manpaths *dirs)
{
	char path_base[] = MANPATH_BASE;
	manpath_parseline(dirs, path_base, '\0');
}

#if HAVE_UNVEIL
int
manpath_unveil(struct manpaths *dirs, int writeable)
{
	char	*file;
	size_t	 i;
	int	 len;

	for (i = 0; i < dirs->sz; i++) {
		if (unveil(dirs->paths[i], "r") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
			    dirs->paths[i], strerror(errno));
			return -1;
		}
		if (writeable == 0)
			continue;
		len = mandoc_asprintf(&file, "%s/mandoc.db~", dirs->paths[i]);
		if (unveil(file, "rwc") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
			    file, strerror(errno));
			free(file);
			return -1;
		}
		file[len - 1] = '\0';
		if (unveil(file, "rwc") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
			    file, strerror(errno));
			free(file);
			return -1;
		}
		free(file);
	}
	return 0;
}
#endif

/*
 * Expand to all manpage directories within the root of each $PATH
 * variable.  For example, having /usr/local/bin in $PATH would (if
 * found) use /usr/local/man and/or /usr/local/share/man.
 */
static void
manpath_add_path(struct manpaths *dirs)
{
	char		 buf[PATH_MAX];
	const char	*dir;
	char		*npath;
	size_t		 sz, pos;

	if ((dir = getenv("PATH")) == NULL)
		return;

	npath = mandoc_strdup(dir);
	for (dir = strtok(npath, ":"); dir != NULL;
	    dir = strtok(NULL, ":")) {
		if (strlcpy(buf, dir, sizeof(buf)) >= sizeof(buf))
			continue;

		/* Look for /bin or /sbin trailers. */

		sz = strlen(buf);
		if (sz >= 4 && strcmp(&buf[sz - 4], "/bin") == 0)
			pos = sz - 4;
		else if (sz >= 5 && strcmp(&buf[sz - 5], "/sbin") == 0)
			pos = sz - 5;
		else
			continue;

		/*
		 * Tack on /man and see if it resolves.
		 * Pass '\0' as the optionto manpath_add because this is
		 * a resolved path, not directly given from the command
		 * line.
		 */

		buf[pos] = '\0';
		if (strlcat(buf, "/man", sizeof(buf)) < sizeof(buf) &&
		    access(buf, R_OK) == 0)
			manpath_add(dirs, buf, '\0');

		/* Tack on /share/man and see if it resolves. */

		buf[pos] = '\0';
		if (strlcat(buf, "/share/man", sizeof(buf)) < sizeof(buf) &&
		    access(buf, R_OK) == 0)
			manpath_add(dirs, buf, '\0');
	}
	free(npath);
}

/*
 * Parse a FULL pathname from a colon-separated list of arrays "path".
 * Does nothing if "path" is NULL.
 */
static void
manpath_parseline(struct manpaths *dirs, char *path, char option)
{
	char	*dir;

	if (path == NULL)
		return;

	for (dir = strtok(path, ":"); dir; dir = strtok(NULL, ":"))
		manpath_add(dirs, dir, option);
}

/*
 * Add a directory to the array, ignoring bad directories.
 * Grow the array one-by-one for simplicity's sake.
 *
 * FIXME: the weird "option" dictates the flag used for the "dir"
 * argument and is used ONLY for error reporting: if NUL, it's set from
 * the configuration file or from defaults.  If 'm' or 'M', it's from
 * those respective options.  This is because in mandoc(1), '-m' is
 * either '-mandoc', '-man', or '-mdoc', and not a path at all such as
 * passed to man(1).  So when invoking mandoc(1), passing "-mdoc"
 * wouldn't result in an error where we expect "-m PATH" in other
 * usages.  We should really just pass this in from the main caller and
 * avoid this altogether.
 */
static void
manpath_add(struct manpaths *dirs, const char *dir, char option)
{
	char		 buf[PATH_MAX]; /* buffer for full path */
	char		*cp;
	struct stat	 sb;
	size_t		 i;

	if (strcmp(dir, "$PATH") == 0) {
		manpath_add_path(dirs);
		return;
	}
	
	if ((cp = realpath(dir, buf)) == NULL)
		goto fail;

	for (i = 0; i < dirs->sz; i++)
		if (strcmp(dirs->paths[i], dir) == 0)
			return;

	if (stat(cp, &sb) == -1)
		goto fail;

	dirs->paths = mandoc_reallocarray(dirs->paths,
	    dirs->sz + 1, sizeof(*dirs->paths));
	dirs->paths[dirs->sz++] = mandoc_strdup(cp);
	return;

fail:
	if (option == '\0')
		return;
	if (option == 'm' && (strcmp(dir, "andoc") == 0 ||
	    strcmp(dir, "an") == 0 || strcmp(dir, "doc") == 0))
		return;
	mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0, "-%c %s: %s",
	    option, dir, strerror(errno));
}

void
manconf_free(struct manconf *conf)
{
	size_t		 i;

	for (i = 0; i < conf->manpath.sz; i++)
		free(conf->manpath.paths[i]);

	free(conf->dbdir);

	free(conf->manpath.paths);
	free(conf->output.pagerhead);
	free(conf->output.pagerfoot);
	free(conf->output.includes);
	free(conf->output.man);
	free(conf->output.paper);
	free(conf->output.style);
	free(conf->output.colours);
	free(conf->output.colourmode);
	free(conf->output.encoding);
}

/*
 * Convert the "dbdir" config value into a path by replacing all
 * instances of $USER and $HOME with the user and home, respectively, if
 * defined.  The configuration's existing dbdir is always unset.
 */
static void
manconf_dbdir(struct manconf *conf, const char *cp)
{
	const char	*user, *ncp, *str, *home;
	char		*ocp;
	size_t		 npos;

	free(conf->dbdir);
	conf->dbdir = NULL;
	conf->dbdir_autogen = 0;

	if (cp == NULL || *cp == '\0')
		return;

	if ((user = getenv("USER")) == NULL)
		user = "";
	if ((home = getenv("HOME")) == NULL)
		home = "";

	while ((ncp = strchr(cp, '$')) != NULL) {
		str = "$";
		npos = 1;
		if (strncmp(ncp, "${HOME}", 7) == 0) {
			str = home;
			npos = 7;
		} else if (strncmp(ncp, "$HOME", 5) == 0 &&
		    (ncp[5] == '\0' || ncp[5] == '/')) {
			str = home;
			npos = 5;
		} else if (strncmp(ncp, "${USER}", 7) == 0) {
			str = user;
			npos = 7;
		} else if (strncmp(ncp, "$USER", 5) == 0 &&
		    (ncp[5] == '\0' || ncp[5] == '/')) {
			str = user;
			npos = 5;
		}
		ocp = conf->dbdir;
		mandoc_asprintf(&conf->dbdir, "%s%.*s%s",
		    ocp == NULL ? "" : ocp,
		    (int)(ncp - cp), cp, str);
		free(ocp);
		cp = ncp + npos;
	}

	ocp = conf->dbdir;
	mandoc_asprintf(&conf->dbdir, "%s%s",
	    ocp == NULL ? "" : ocp, cp);
	free(ocp);

	if ((ocp = strrchr(conf->dbdir, ' ')) != NULL) {
		if (strcmp(ocp + 1, "autogenerate") == 0) {
			conf->dbdir_autogen = 1;
			*ocp = '\0';
		}
	}
}

/*
 * Parse a man.conf(5) "file" into "conf".  If "use_path_from_file" is
 * zero, don't set the manpath of the configuration.
 */
static void
manconf_file(struct manconf *conf, const char *file,
    int use_path_from_file)
{
	char		*def; /* manpath defaults */
	FILE		*stream; /* stream of "file" */
	char		*line = NULL, /* current line in stream */
			*cp, /* first non-whitespace in line */
			*ep; /* last non-whitespace in line */
	enum manconfttok tok; /* current conf token of line */
	size_t		 linesz = 0,
			 toklen;
	ssize_t		 linelen;

	def = mandoc_strdup(MANPATH_DEFAULT);

	if ((stream = fopen(file, "r")) == NULL)
		goto out;

	while ((linelen = getline(&line, &linesz, stream)) != -1) {
		cp = line;
		ep = cp + linelen - 1;
		while (ep > cp && isspace((unsigned char)*ep))
			*ep-- = '\0';
		while (isspace((unsigned char)*cp))
			cp++;
		/* Ignore comment lines. */
		if (cp == ep || *cp == '#')
			continue;

		for (tok = 0; tok < MANCONF_TTOKEN__MAX; tok++) {
			toklen = strlen(manconfttoks[tok]);
			if (cp + toklen <= ep + 1 &&
			    (isspace((unsigned char)cp[toklen]) ||
			     cp[toklen] == '\0') &&
			    strncmp(cp, manconfttoks[tok], toklen) == 0) {
				cp += toklen;
				while (isspace((unsigned char)*cp))
					cp++;
				break;
			}
		}

		switch (tok) {
		case MANCONF_TTOKEN_manpath:
			if (use_path_from_file) {
				if (*cp == '\0')
					manpath_parseline(&conf->manpath, def, '\0');
				else
					manpath_add(&conf->manpath, cp, '\0');
			}
			*def = '\0';
			break;
		case MANCONF_TTOKEN_output:
			manconf_output(&conf->output, cp, 1);
			break;
		case MANCONF_TTOKEN_dbdir:
			manconf_dbdir(conf, cp);
			break;
		default:
			break;
		}
	}
	free(line);
	fclose(stream);

out:
	if (use_path_from_file && *def != '\0')
		manpath_parseline(&conf->manpath, def, '\0');
	free(def);
}

/*
 * Compute the width from the provided configuration.  This is either a
 * straight number (columns), a percentage (of the visible terminal
 * width), or an inequality of the minimum and/or maximum.
 */
static int
manconf_width(struct manoutput *conf, const char *cp)
{
	const char	*errstr; /* return from strtonum */
	size_t		 min, /* minimum read in */
			 max, /* maximum read in */
			 pct; /* percent read in */

	/* If a straight number was given, use it directly. */

	conf->width_min = conf->width_max = 0;
	conf->width_percent = 1.0;
	conf->width_fixed = strtonum(cp, 1, 1000, &errstr);
	if (errstr == NULL)
		return 0;

	conf->width_fixed = 0;
	min = max = 0;

	/*
	 * Try to read inequalities that bound the space.
	 * This won't work well if the string is malformatted (such as
	 * 20<20asdf), but it works fine for normative input.
	 * This always has a non-zero "min" (bounding below), but "max"
	 * can be zero (unbounded, thus using the fixed terminal width
	 * if available).
	 */

	if (sscanf(cp, "%zu<%zu%%<%zu", &min, &pct, &max) != 3) {
		if (sscanf(cp, "%zu%%<%zu", &pct, &max) == 2)
			min = 1;
		else if (sscanf(cp, "%zu<%zu%%", &min, &pct) == 2)
			max = 0;
		else if (sscanf(cp, "%zu%%", &pct) == 1) {
			min = 1;
			max = 0;
		} else {
			mandoc_msg(MANDOCERR_BADVAL_BAD, 0, 0,
			    "-O width=%s is invalid", cp);
			return -1;
		}
	}

	if (max != 0 && min > max) {
		mandoc_msg(MANDOCERR_BADVAL_BAD, 0, 0,
		    "-O width=%s min > max", cp);
		return -1;
	}

	if (pct <= 0 || pct > 100) {
		mandoc_msg(MANDOCERR_BADVAL_BAD, 0, 0,
		    "-O width=%s percent must be (0, 100]", cp);
		return -1;
	}

	conf->width_min = min;
	conf->width_max = max;
	conf->width_percent = (pct / 100.0);
	return 0;
}

int
manconf_output(struct manoutput *conf, const char *cp, int fromfile)
{
	const struct {
		const char *name;
		enum manconftok tok;
	} tokmap[] = {
		{ "includes",		MANCONF_TOKEN_includes },
		{ "man",		MANCONF_TOKEN_man },
		{ "paper",		MANCONF_TOKEN_paper },
		{ "style",		MANCONF_TOKEN_style },
		{ "indent",		MANCONF_TOKEN_indent },
		{ "width",		MANCONF_TOKEN_width },
		{ "pager-head",		MANCONF_TOKEN_pagerhead },
		{ "pager-foot",		MANCONF_TOKEN_pagerfoot },
		{ "outfilename",	MANCONF_TOKEN_outfilename },
		{ "tagfilename",        MANCONF_TOKEN_tagfilename },
		{ "colours",		MANCONF_TOKEN_colours },
		{ "colors",		MANCONF_TOKEN_colours },
		{ "colourmode",		MANCONF_TOKEN_colourmode },
		{ "colormode",		MANCONF_TOKEN_colourmode },
		{ "encoding",		MANCONF_TOKEN_encoding },
		{ "tag",		MANCONF_TOKEN_tag },
		{ "fragment",		MANCONF_TOKEN_fragment },
		{ "manpath",		MANCONF_TOKEN_manpath },
		{ "noval",		MANCONF_TOKEN_noval },
		{ "toc",		MANCONF_TOKEN_toc },
		{ "links",		MANCONF_TOKEN_links },
		{ "pager-nomarginalia",	MANCONF_TOKEN_pagernomarginalia },
		{ NULL,			MANCONF_TOKEN__MAX },
	};                              
	const char	*errstr;        
	char		*oldval = NULL; 
	size_t		 len, i;

	/* Find a case-sensitive key from tokmap. */

	for (i = 0; tokmap[i].name != NULL; i++) {
		len = strlen(tokmap[i].name);
		if (strncmp(cp, tokmap[i].name, len) == 0 &&
		    strchr(" =	", cp[len]) != NULL) {
			cp += len;
			if (*cp == '=')
				cp++;
			while (isspace((unsigned char)*cp))
				cp++;
			break;
		}
	}

	/* See whether the key requires an argument. */

	if (tokmap[i].tok < MANCONF_TOKEN_ARGS_OPT && *cp == '\0') {
		mandoc_msg(MANDOCERR_BADVAL_MISS, 0, 0, "-O %s=?",
		    tokmap[i].name);
		return -1;
	}
	if (tokmap[i].tok > MANCONF_TOKEN_ARGS_FLAG &&
	    tokmap[i].tok < MANCONF_TOKEN__MAX && *cp != '\0') {
		mandoc_msg(MANDOCERR_BADVAL, 0, 0, "-O %s=%s",
		    tokmap[i].name, cp);
		return -1;
	}

	/* Process the key-value pair. */

	switch (tokmap[i].tok) {
	case MANCONF_TOKEN_includes:
		if (conf->includes != NULL) {
			oldval = mandoc_strdup(conf->includes);
			break;
		}
		conf->includes = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_man:
		if (conf->man != NULL) {
			oldval = mandoc_strdup(conf->man);
			break;
		}
		conf->man = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_paper:
		if (conf->paper != NULL) {
			oldval = mandoc_strdup(conf->paper);
			break;
		}
		conf->paper = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_style:
		if (conf->style != NULL) {
			oldval = mandoc_strdup(conf->style);
			break;
		}
		conf->style = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_indent:
		if (conf->indent) {
			mandoc_asprintf(&oldval, "%zu", conf->indent);
			break;
		}
		conf->indent = strtonum(cp, 0, 1000, &errstr);
		if (errstr == NULL)
			return 0;
		mandoc_msg(MANDOCERR_BADVAL_BAD, 0, 0,
		    "-O indent=%s is %s", cp, errstr);
		return -1;
	case MANCONF_TOKEN_width:
		if (conf->width_fixed) {
			mandoc_asprintf(&oldval, "%zu", conf->width_fixed);
			break;
		} else if (conf->width_min && conf->width_max) {
			mandoc_asprintf(&oldval, "%zu<%zu%%<%zu",
			    conf->width_min,
			    (size_t)(conf->width_percent * 100.0),
			    conf->width_max);
			break;
		} else if (conf->width_min) {
			mandoc_asprintf(&oldval, "%zu<%zu%%",
			    conf->width_min,
			    (size_t)(conf->width_percent * 100.0));
			break;
		} else if (conf->width_max) {
			mandoc_asprintf(&oldval, "%zu%%<%zu",
			    (size_t)(conf->width_percent * 100.0),
			    conf->width_max);
			break;
		}
		return manconf_width(conf, cp);
	case MANCONF_TOKEN_pagerhead:
		if (conf->pagerhead != NULL) {
			oldval = mandoc_strdup(conf->pagerhead);
			break;
		}
		conf->pagerhead = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_pagerfoot:
		if (conf->pagerfoot != NULL) {
			oldval = mandoc_strdup(conf->pagerfoot);
			break;
		}
		conf->pagerfoot = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_outfilename:
		if (conf->outfilename != NULL) {
			oldval = mandoc_strdup(conf->outfilename);
			break;
		}
		conf->outfilename = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_tagfilename:
		if (conf->tagfilename != NULL) {
			oldval = mandoc_strdup(conf->tagfilename);
			break;
		}
		conf->tagfilename = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_colours:
		if (conf->colours != NULL) {
			oldval = mandoc_strdup(conf->colours);
			break;
		}
		conf->colours = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_colourmode:
		if (conf->colourmode != NULL) {
			oldval = mandoc_strdup(conf->colourmode);
			break;
		}
		conf->colourmode = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_encoding:
		if (conf->encoding != NULL) {
			oldval = mandoc_strdup(conf->encoding);
			break;
		}
		conf->encoding = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_tag:
		if (conf->tag != NULL) {
			oldval = mandoc_strdup(conf->tag);
			break;
		}
		conf->tag = mandoc_strdup(cp);
		return 0;
	case MANCONF_TOKEN_manpath:
		conf->manpath = 1;
		return 0;
	case MANCONF_TOKEN_fragment:
		conf->fragment = 1;
		return 0;
	case MANCONF_TOKEN_noval:
		conf->noval = 1;
		return 0;
	case MANCONF_TOKEN_toc:
		conf->toc = 1;
		return 0;
	case MANCONF_TOKEN_links:
		conf->links = 1;
		return 0;
	case MANCONF_TOKEN_pagernomarginalia:
		conf->pagernomarginalia = 1;
		return 0;
	default:
		mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0, "-O %s", cp);
		return -1;
	}
	if (fromfile) {
		free(oldval);
		return 0;
	} else {
		mandoc_msg(MANDOCERR_BADVAL_DUPE, 0, 0,
		    "-O %s=%s: already set to %s", tokmap[i].name, cp, oldval);
		free(oldval);
		return -1;
	}
}
