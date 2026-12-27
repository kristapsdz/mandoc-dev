/* $Id: main.c,v 1.372 2026/10/12 02:39:33 schwarze Exp $ */
/*
 * Copyright (c) 2010-2012, 2014-2021, 2025, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2008-2012 Kristaps Dzonsons <kristaps@bsd.lv>
 * Copyright (c) 2010 Joerg Sonnenberger <joerg@netbsd.org>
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
 * Main program for mandoc(1), man(1), apropos(1), whatis(1), and help(1).
 */
#include "config.h"

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/param.h>	/* MACHINE */
#include <sys/stat.h>
#include <sys/wait.h>

#include <assert.h>
#include <ctype.h>
#if HAVE_ERR
#include <err.h>
#endif
#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <glob.h>
#include <limits.h>
#include <paths.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "mandoc_aux.h"
#include "mandoc.h"
#include "mandoc_xr.h"
#include "roff.h"
#include "mdoc.h"
#include "man.h"
#include "mandoc_parse.h"
#include "tag.h"
#include "term_tag.h"
#include "main.h"
#include "manconf.h"
#include "mansearch.h"
#include "libpager.h"

enum	outmode {
	OUTMODE_DEF = 0, /* transitional before below... */
	OUTMODE_FLN, /* man -w */
	OUTMODE_LST, /* apropos, whatis */
	OUTMODE_ALL, /* man -a, -h, -l */
	OUTMODE_ONE /* man, help */
};

enum	outt {
	OUTT_ASCII = 0,	/* -Tascii */
	OUTT_LOCALE,	/* -Tlocale */
	OUTT_UTF8,	/* -Tutf8 */
	OUTT_TREE,	/* -Ttree */
	OUTT_MAN,	/* -Tman */
	OUTT_HTML,	/* -Thtml */
	OUTT_MARKDOWN,	/* -Tmarkdown */
	OUTT_LINT,	/* -Tlint */
	OUTT_PS,	/* -Tps */
	OUTT_PDF	/* -Tpdf */
};

/*
 * Manage output.  Most of this is geared toward terminal output
 * (pagers, etc.), but it also contains general output data for all
 * media (e.g., HTML).
 */
struct	outstate {
	struct tag_files *tag_files;	/* Tagging state variables (or NULL). */
	void		 *outdata;	/* data for output */
	char		**argv;		/* Pager and arguments. */
	int		  argc;		/* Number of pager arguments. */
	int		  use_pager;	/* Use internal/external pager. */
	int		  wstop;	/* stop after a file with a warning */
	int		  had_output;	/* Some output was generated. */
	enum outt	  outtype;	/* which output to use */
	char		 *memstream;	/* memstream opt backing "out" */
	size_t		  memstream_size; /* memstream opt backing "out" */
	FILE		 *out;		/* output for terminal backends */
};

/*
 * When actually displaying terminal manpages, whether through the
 * internal or external pager, this gathers all of the necessary
 * components into a single struct.
 */
struct	process {
	struct mparse		 *mp;
	struct manpage		 *res;
	struct roff_meta	**resmetas;
	size_t			  ressz;
	struct outstate		 *outst;
	struct manconf		 *conf;
	int			  startdir;
};

int			  mandocdb(int, char *[]);

static	void		  check_xr(const struct manconf *, struct manpaths *,
				int);
static	int		  find_prog(const char *, char **);
static	int		  fs_search(const struct mansearch *,
				const struct manpaths *, const char *,
				struct manpage **, size_t *);
static	void		  glob_esc(char **, const char *, const char *);
static	void		  outdata_alloc(struct outstate *, struct manoutput *);
static	void		  outdata_free(struct outstate *);
static	void		  run_pager(struct outstate *, char *);
static	pid_t		  spawn_pager(struct outstate *, char *);
static	int		  configure_pager(struct outstate *, const char *);
static	void		  usage(enum argmode) __attribute__((__noreturn__));
static	int		  woptions(char *, enum mandoc_os *, int *);
static	int		  resolve_manpages(const struct mansearch *,
				struct manpage **, size_t *, enum outmode,
				int, char *[], const struct manconf *);
static	void		  parse_and_output(struct process *,
				struct libpager_update *);
static	int		  parse_and_output_libpager(void *,
				struct libpager_update *);

static	const int sec_prios[] = {1, 4, 5, 8, 6, 3, 7, 2, 9};
static	char		  help_arg[] = "help";
static	char		 *help_argv[] = {help_arg, NULL};


int
main(int argc, char *argv[])
{
	struct process	 process;	/* terminal output */
	struct libpager	 pager;		/* internal pager */
	struct winsize	 ws;		/* result of ioctl(TIOCGWINSZ) */
	struct manconf	 conf;		/* Manpaths and output options. */
	struct outstate	 outst;		/* Output state. */
	struct mansearch search;	/* Search options. */
	struct manpage	*res;		/* Complete list of search results. */
	struct mparse	*mp;		/* Opaque parser object. */
	const char	*conf_file;	/* -C: alternate config file. */
	const char	*os_s;		/* -I: Operating system for display. */
	const char	*progname;	/* program name */
	const char	*defpager;	/* -P: pager */
	char		*makewhatis;	/* absolute path to makewhatis */
	char		*defpaths;	/* -M: override manpaths. */
	char		*auxpaths;	/* -m: additional manpaths. */
	char		*oarg;		/* -O: output option string. */
	char		*tagarg;	/* -O tag: default value. */
	unsigned char	*uc;
	size_t		 ressz;		/* Number of elements in res[]. */
	size_t		 i;
	int		 options;	/* Parser options. */
	int		 show_usage;	/* Invalid argument: give up. */
	int		 startdir = -1;	/* File descriptor for check_xr(). */
	int		 c;
	enum mandoc_os	 os_e;		/* Check base system conventions. */
	enum outmode	 outmode;	/* According to command line. */

#if DEBUG_MEMORY
	mandoc_dbg_init(argc, argv);
#endif
#if HAVE_PROGNAME
	progname = getprogname();
#else
	if (argc < 1)
		progname = "mandoc";
	else if ((progname = strrchr(argv[0], '/')) == NULL)
		progname = argv[0];
	else
		++progname;
	setprogname(progname);
#endif

	mandoc_msg_setoutfile(stderr);
	if (strncmp(progname, "mandocdb", 8) == 0 ||
	    strcmp(progname, BINM_MAKEWHATIS) == 0)
		return mandocdb(argc, argv);

	/* Search options. */

	memset(&conf, 0, sizeof(conf));
	conf_file = NULL;
	defpaths = auxpaths = NULL;
	defpager = NULL;

	memset(&search, 0, sizeof(struct mansearch));
	search.outkey = "Nd";
	oarg = NULL;

	if (strcmp(progname, BINM_MAN) == 0)
		search.argmode = ARG_NAME;
	else if (strcmp(progname, BINM_APROPOS) == 0)
		search.argmode = ARG_EXPR;
	else if (strcmp(progname, BINM_WHATIS) == 0)
		search.argmode = ARG_WORD;
	else if (strncmp(progname, "help", 4) == 0)
		search.argmode = ARG_NAME;
	else
		search.argmode = ARG_FILE;

	/* Parser options. */

	options = MPARSE_SO | MPARSE_UTF8 | MPARSE_LATIN1;
	os_e = MANDOC_OS_OTHER;
	os_s = NULL;

	/* Formatter options. */

	memset(&outst, 0, sizeof(outst));
	outst.tag_files = NULL;
	outst.outtype = OUTT_LOCALE;
	outst.use_pager = 1;
	outst.out = stdout;

	show_usage = 0;
	outmode = OUTMODE_DEF;

	while ((c = getopt(argc, argv,
	    "aC:cfhI:iK:klM:m:O:P:S:s:T:VW:w")) != -1) {
		if (c == 'i' && search.argmode == ARG_EXPR) {
			optind--;
			break;
		}
		switch (c) {
		case 'a':
			outmode = OUTMODE_ALL;
			break;
		case 'C':
			conf_file = optarg;
			break;
		case 'c':
			outst.use_pager = 0;
			break;
		case 'f':
			search.argmode = ARG_WORD;
			break;
		case 'h':
			conf.output.synopsisonly = 1;
			outst.use_pager = 0;
			outmode = OUTMODE_ALL;
			break;
		case 'I':
			if (strncmp(optarg, "os=", 3) != 0) {
				mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0,
				    "-I %s", optarg);
				return mandoc_msg_getrc();
			}
			if (os_s != NULL) {
				mandoc_msg(MANDOCERR_BADARG_DUPE, 0, 0,
				    "-I %s", optarg);
				return mandoc_msg_getrc();
			}
			os_s = optarg + 3;
			break;
		case 'K':
			options &= ~(MPARSE_UTF8 | MPARSE_LATIN1);
			if (strcmp(optarg, "utf-8") == 0)
				options |=  MPARSE_UTF8;
			else if (strcmp(optarg, "iso-8859-1") == 0)
				options |=  MPARSE_LATIN1;
			else if (strcmp(optarg, "us-ascii") != 0) {
				mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0,
				    "-K %s", optarg);
				return mandoc_msg_getrc();
			}
			break;
		case 'k':
			search.argmode = ARG_EXPR;
			break;
		case 'l':
			search.argmode = ARG_FILE;
			outmode = OUTMODE_ALL;
			break;
		case 'M':
			defpaths = optarg;
			break;
		case 'm':
			auxpaths = optarg;
			break;
		case 'O':
			oarg = optarg;
			break;
		case 'P':
			defpager = optarg;
			break;
		case 'S':
			search.arch = optarg;
			break;
		case 's':
			search.sec = optarg;
			break;
		case 'T':
			if (strcmp(optarg, "ascii") == 0)
				outst.outtype = OUTT_ASCII;
			else if (strcmp(optarg, "lint") == 0) {
				outst.outtype = OUTT_LINT;
				mandoc_msg_setoutfile(stdout);
				mandoc_msg_setmin(MANDOCERR_BASE);
			} else if (strcmp(optarg, "tree") == 0)
				outst.outtype = OUTT_TREE;
			else if (strcmp(optarg, "man") == 0)
				outst.outtype = OUTT_MAN;
			else if (strcmp(optarg, "html") == 0)
				outst.outtype = OUTT_HTML;
			else if (strcmp(optarg, "markdown") == 0)
				outst.outtype = OUTT_MARKDOWN;
			else if (strcmp(optarg, "utf8") == 0)
				outst.outtype = OUTT_UTF8;
			else if (strcmp(optarg, "locale") == 0)
				outst.outtype = OUTT_LOCALE;
			else if (strcmp(optarg, "ps") == 0)
				outst.outtype = OUTT_PS;
			else if (strcmp(optarg, "pdf") == 0)
				outst.outtype = OUTT_PDF;
			else {
				mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0,
				    "-T %s", optarg);
				return mandoc_msg_getrc();
			}

			/*
			 * Pager is not valid for any output type other
			 * than the terminal ones.
			 */

			if (outst.outtype > OUTT_UTF8)
				outst.use_pager = 0;
			break;
		case 'W':
			if (woptions(optarg, &os_e, &outst.wstop) == -1)
				return mandoc_msg_getrc();
			break;
		case 'w':
			outmode = OUTMODE_FLN;
			break;
		default:
			show_usage = 1;
			break;
		}
	}

	if (show_usage)
		usage(search.argmode);

	/* Postprocess options. */

	switch (outmode) {
	case OUTMODE_DEF:
		switch (search.argmode) {
		case ARG_FILE:
			outmode = OUTMODE_ALL;
			outst.use_pager = 0;
			break;
		case ARG_NAME:
			outmode = OUTMODE_ONE;
			break;
		default:
			outmode = OUTMODE_LST;
			break;
		}
		break;
	case OUTMODE_FLN:
		if (search.argmode == ARG_FILE)
			outmode = OUTMODE_ALL;
		break;
	case OUTMODE_ALL:
		break;
	case OUTMODE_LST:
	case OUTMODE_ONE:
		abort();
	}

	if (oarg != NULL) {
		if (outmode == OUTMODE_LST)
			search.outkey = oarg;
		else {
			while (oarg != NULL) {
				if (manconf_output(&conf.output,
				    strsep(&oarg, ","), 0) == -1)
					return mandoc_msg_getrc();
			}
		}
	}

	if (outst.outtype != OUTT_TREE || conf.output.noval == 0)
		options |= MPARSE_VALIDATE;

	if (outmode == OUTMODE_FLN ||
	    outmode == OUTMODE_LST ||
	    (conf.output.outfilename == NULL &&
	     conf.output.tagfilename == NULL &&
	     isatty(STDOUT_FILENO) == 0))
		outst.use_pager = 0;

	/*
	 * Parse the configuration file before the first unveil(2)
	 * because it requires realpath(3) on the manpath directories.
	 * Operating-system specific .Xr validation additionally
	 * requires a separate base system manpath.
	 * Do the same for finding the makewhatis absolute path.
	 */

	manconf_parse(&conf, conf_file, defpaths, auxpaths);
	if (mandoc_msg_getmin() < MANDOCERR_STYLE)
		manpath_base(&conf.basepath);
	search.mandocdb_dir = conf.dbdir;
	/* TODO: free me... */
	find_prog(BINM_MAKEWHATIS, &makewhatis);

	/*
	 * If the output is terminal-based, try to prime our visible
	 * width now.
	 */

	if (outst.outtype <= OUTT_UTF8 &&
	    ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != -1)
		conf.output.width_visible = ws.ws_col - 1;

	/*
	 * Figure out access to the pager executable first, before any
	 * other unveil(2), because this requires testing with access(2).
	 */

	if (outst.use_pager > 0 &&
	    conf.output.outfilename == NULL &&
	    conf.output.tagfilename == NULL &&
	    configure_pager(&outst, defpager) == -1)
		return mandoc_msg_getrc();

#if HAVE_UNVEIL
	/*
	 * If using dbdir for the location of mandoc.db, allow reading
	 * from the directory containing the databases.  We'll also need
	 * to run makewhatis on demand.
	 */

	if (conf.dbdir != NULL) {
		if (conf.dbdir_autogen && makewhatis != NULL &&
		    unveil(makewhatis, "x") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0,
			    "%s: %s", makewhatis, strerror(errno));
			return mandoc_msg_getrc();
		}
		if (unveil(conf.dbdir, "r") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
			    conf.dbdir, strerror(errno));
			return mandoc_msg_getrc();
		}
	}

	/*
	 * Restrict file system access.  If using mandoc.db(5),
	 * allow reading from all user-specified manpaths.
	 * For operating-system specific .Xr validation, allow
	 * reading from the base system directories even when
	 * those aren't included in the user-specified manpath.
	 */

	if ((search.argmode != ARG_FILE ||
	     mandoc_msg_getmin() < MANDOCERR_WARNING) &&
	    manpath_unveil(&conf.manpath, 0) == -1)
		return mandoc_msg_getrc();
	if (mandoc_msg_getmin() < MANDOCERR_STYLE &&
	    manpath_unveil(&conf.basepath, 0) == -1)
		return mandoc_msg_getrc();

	/*
	 * For man -l and mandoc, allow read access to the whole file system.
	 * Do not attempt to unveil command line arguments individually
	 * because having many of them is a legitimate use case.
	 */

	if (search.argmode == ARG_FILE) {
		if (unveil("/", "r") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "/: %s",
			    strerror(errno));
			return mandoc_msg_getrc();
		}
	}

	/*
	 * For the -T locale, utf8, and markdown output formats,
	 * setlocale(3) needs to read locale configuration files.
	 */

	if (outst.outtype == OUTT_LOCALE || outst.outtype == OUTT_UTF8 ||
	    outst.outtype == OUTT_MARKDOWN) {
		if (unveil(_PATH_LOCALE, "r") == -1) {
			mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
			    _PATH_LOCALE, strerror(errno));
			return mandoc_msg_getrc();
		}
	}
#endif

	/*
	 * If using the pager, set up output files, including temporary
	 * ones.  This also sets up indirection for stdout.  FIXME:
	 * instead of playing with dup2 in term_tag_init(), just have
	 * each output carry a FILE for its output.  This is how the
	 * terminal backend does it.
	 * If using the internal pager, prepare the output to go into a
	 * memory stream.
	 */

	if (outst.use_pager > 0) {
#if HAVE_UNVEIL
		if (conf.output.outfilename == NULL ||
		    conf.output.tagfilename == NULL) {
			if (unveil("/tmp", "rwc") == -1) {
				mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
				    "/tmp", strerror(errno));
				return mandoc_msg_getrc();
			}
		}
		if (conf.output.outfilename != NULL) {
			if (unveil(conf.output.outfilename, "wc") == -1) {
				mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
				    conf.output.outfilename, strerror(errno));
				return mandoc_msg_getrc();
			}
		}
		if (conf.output.tagfilename != NULL) {
			if (unveil(conf.output.tagfilename, "wc") == -1) {
				mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
				    conf.output.tagfilename, strerror(errno));
				return mandoc_msg_getrc();
			}
		}
#endif
		/*
		 * If this returns NULL, then we failed to set up the
		 * external pager's input files.  FIXME: this is
		 * unnecessarily harsh: we should still allow the
		 * external pager to run if the tag files don't
		 * generate, but this doesn't let us do that.
		 */

		outst.tag_files = term_tag_init(conf.output.outfilename,
		    outst.outtype == OUTT_HTML ? ".html" : "",
		    conf.output.tagfilename);
	} else if (outst.use_pager < 0) {
		outst.out = open_memstream(&outst.memstream,
		    &outst.memstream_size);
		if (outst.out == NULL) {
			mandoc_msg(MANDOCERR_OPEN_MEMSTREAM, 0, 0,
			    "NULL: %s", strerror(errno));
			return mandoc_msg_getrc();
		}
	}

#if HAVE_PLEDGE
	/*
	 * Restrict access to system calls.
	 * Basic operation: stdio and rpath.
	 * If also having a dbdir with autogeneration: also require
	 * exec/proc (the makewhatis will already be unveiled).
	 * If needing an extenral pager: additionally cpath, tty, and
	 * also proc/exec for the pager.
	 * If needing the internal pager: additional tty.
	 */

	if (outst.use_pager == 0) { /* Needed to read manuals. */
		c = !conf.dbdir_autogen ?
		    pledge("stdio rpath", NULL) :
		    pledge("stdio rpath exec proc", NULL);
	} else if (outst.use_pager < 0) {
		c = !conf.dbdir_autogen ?
		    pledge("stdio rpath tty", NULL) :
		    pledge("stdio rpath tty exec proc", NULL);
	} else	/* Needed for spawn_pager() and term_tag_unlink(). */
		c = pledge("stdio rpath cpath tty proc exec", NULL);

	if (c == -1) {
		mandoc_msg(MANDOCERR_PLEDGE, 0, 0, "%s", strerror(errno));
		return mandoc_msg_getrc();
	}
#elif HAVE_UNVEIL
	/* XXX: why would we ever get here!? */
	if (unveil(NULL, NULL) == -1) {
		mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "NULL: %s",
		    strerror(errno));
		return mandoc_msg_getrc();
	}
#endif

	/* Parse arguments. */

	if (argc > 0) {
		argc -= optind;
		argv += optind;
	}

	/*
	 * Quirks for help(1) and man(1),
	 * in particular for a section argument without -s.
	 */

	if (search.argmode == ARG_NAME) {
		if (*progname == 'h') {
			if (argc == 0) {
				argv = help_argv;
				argc = 1;
			}
		} else if (argc > 1 &&
		    ((uc = (unsigned char *)argv[0]) != NULL) &&
		    ((isdigit(uc[0]) && (uc[1] == '\0' ||
		      isalpha(uc[1]))) ||
		     (uc[0] == 'n' && uc[1] == '\0'))) {
			search.sec = (char *)uc;
			argv++;
			argc--;
		}
		if (search.arch == NULL)
			search.arch = getenv("MACHINE");
#ifdef MACHINE
		if (search.arch == NULL)
			search.arch = MACHINE;
#endif
		if (outmode == OUTMODE_ONE)
			search.firstmatch = 1;
	}

	/*
	 * Use the first argument for -O tag in addition to
	 * using it as a search term for man(1) or apropos(1).
	 */

	if (conf.output.tag != NULL && *conf.output.tag == '\0') {
		tagarg = argc > 0 && search.argmode == ARG_EXPR ?
		    strchr(*argv, '=') : NULL;
		conf.output.tag = tagarg == NULL ? *argv : tagarg + 1;
	}

	/*
	 * Resolve possible manpages from search parameters and outmode
	 * into res and ressz.
	 */

	c = resolve_manpages(&search, &res, &ressz, outmode, argc,
	    argv, &conf);
	if (c < 0) {
		manconf_free(&conf);
		return (int)mandoc_msg_getrc();
	} else if (c == 0)
		goto out;

	/* Now the fun part of managing output! */

	switch (outmode) {
	case OUTMODE_FLN:
		/*
		 * Just the output file (e.g., man -w).
		 */
		for (i = 0; i < ressz; i++)
			puts(res[i].file);
		break;
	case OUTMODE_LST:
		/*
		 * List of manpages: apropos, whatis.
		 */
		mchars_alloc();
		outdata_alloc(&outst, &conf.output);
		switch (outst.outtype) {
		case OUTT_UTF8:
		case OUTT_LOCALE:
		case OUTT_ASCII:
		case OUTT_PDF:
		case OUTT_PS:
			terminal_apropos(outst.outdata, res, ressz,
			    &conf.manpath, &conf.output);
			break;
		case OUTT_MARKDOWN:
			markdown_apropos(outst.outdata, res, ressz,
			    &conf.manpath);
			break;
		case OUTT_HTML:
			html_apropos(outst.outdata, res, ressz,
			    &conf.manpath);
			break;
		default:
			/* -Tlint and -Ttree just pass through. */
			break;
		}
		outdata_free(&outst);
		mchars_free();
		break;
	default:
		/*
		 * Manpage itself: man.
		 */
		if (search.argmode == ARG_FILE && auxpaths != NULL) {
			if (strcmp(auxpaths, "doc") == 0)
				options |= MPARSE_MDOC;
			else if (strcmp(auxpaths, "an") == 0)
				options |= MPARSE_MAN;
		}

		mchars_alloc();
		mp = mparse_alloc(options, os_e, os_s);

		/*
		 * Position in file-system for subsequent chdir()
		 * invocations, so that we return to a reliable base in
		 * case we need to mix up relative and non-relative path
		 * lookups.
		 */

		if (search.argmode == ARG_FILE &&
		    mandoc_msg_getmin() < MANDOCERR_WARNING &&
		    (startdir = open(".", O_RDONLY | O_DIRECTORY)) == -1)
			mandoc_msg(MANDOCERR_OPEN, 0, 0,
			    "initial working directory: %s",
			    strerror(errno));

		/* Set up the parse/output context. */

		memset(&process, 0, sizeof(struct process));
		process.mp = mp;
		process.res = res;
		process.resmetas = mandoc_calloc(ressz,
		    sizeof(struct roff_meta *));
		process.ressz = ressz;
		process.outst = &outst;
		process.conf = &conf;
		process.startdir = startdir;

		/*
		 * If using the internal pager, set up the internal
		 * pager context and route to its control.  It will exit
		 * when finished.  Otherwise (external pager or the
		 * pager failed), just pump to stdout.
		 */

		if (outst.use_pager < 0 && ressz > 0) {
			/* Force using ANSI encoding. */
			free(conf.output.encoding);
			conf.output.encoding = mandoc_strdup("ansi");
			pager.arg = &process;
			pager.width_fixed = conf.output.width_fixed;
			pager.width_percent = conf.output.width_percent;
			pager.width_max = conf.output.width_max;
			pager.width_min = conf.output.width_min;
			pager.process = parse_and_output_libpager;
			libpager_run(&pager,
			    conf.output.pagerhead,
			    conf.output.pagerfoot);
		} else if (ressz > 0)
			parse_and_output(&process, NULL);

		if (startdir != -1)
			close(startdir);

		/*
		 * Did we find the requested tag?
		 * If not, output an error message.
		 */

		if (conf.output.tag != NULL &&
		    conf.output.tag_found == 0) {
			mandoc_msg(MANDOCERR_TAG, 0, 0, "%s",
			    conf.output.tag);
			conf.output.tag = NULL;
		}

		mparse_free_detached(process.resmetas, process.ressz);
		outdata_free(&outst);
		mandoc_xr_free();
		mparse_free(mp);
		mchars_free();
		break;
	}

	/* Now external pager display and cleanup begins. */
out:
	mansearch_free(res, ressz);
	if (search.argmode != ARG_FILE)
		manconf_free(&conf);

	if (outst.use_pager < 0) {
		/*
		 * Simply close terminal output and delete the memory
		 * store that it manages.
		 */
		if (outst.out != NULL)
			fclose(outst.out);
		free(outst.memstream);
	} else if (outst.use_pager > 0) {
		/*
		 * If we created our tag files, close everything out and
		 * transfer control to the pager.
		 */
		if (outst.tag_files != NULL) {
			if (term_tag_close() != -1 &&
			    conf.output.outfilename == NULL &&
			    conf.output.tagfilename == NULL &&
			    ressz > 0)
				run_pager(&outst, conf.output.tag);
			term_tag_unlink();
		}
	}
	
	/*
	 * If we had output and something went wrong, direct the viewer
	 * to look for the error messages.
	 */

	if (outst.had_output && outst.outtype != OUTT_LINT)
		mandoc_msg_summary();

#if DEBUG_MEMORY
	mandoc_dbg_finish();
#endif
	return (int)mandoc_msg_getrc();
}

/*
 * From the parameters in "search", find manpages in manpaths (from
 * "conf") that match.  This can optionally pull in argc and argv for
 * directly querying there.
 *
 * Return <0 if should immediately return with mandoc_msg_getrc().
 * Return 0 if should goto out.
 * Return 1 if should fall through.
 */
static int
resolve_manpages(const struct mansearch *search, struct manpage	**res,
    size_t *ressz, enum outmode outmode, int argc, char *argv[],
    const struct manconf *conf)
{
	size_t		 i,
			 resnsz; /* results from mansearch() */
	struct manpage	*resn; /* results from mansearch() */
	int		 best_prio, prio;
	size_t		 ib, ssz;
	const char	*sec, *ep;

	*res = NULL;
	*ressz = 0;

	if (search->argmode == ARG_NAME) {
		/*
		 * man(1): Resolve each name individually.
		 */
		if (argc < 1) {
			if (outmode != OUTMODE_FLN)
				usage(ARG_NAME);
			if (conf->manpath.sz == 0) {
				warnx("The manpath is empty.");
				mandoc_msg_setrc(MANDOCLEVEL_BADARG);
			} else {
				for (i = 0; i + 1 < conf->manpath.sz; i++)
					printf("%s:", conf->manpath.paths[i]);
				printf("%s\n", conf->manpath.paths[i]);
			}
			return -1;
		}
		for ( ; argc > 0; argc--, argv++) {
			(void)mansearch(search, conf, 1, argv, &resn,
			    &resnsz);
			if (resnsz == 0)
				(void)fs_search(search, &conf->manpath,
				    *argv, &resn, &resnsz);
			if (resnsz == 0) {
				if (search->arch != NULL &&
				    arch_valid(search->arch, OSENUM) == 0)
					warnx("Unknown architecture \"%s\".",
					    search->arch);
				else if (search->sec != NULL)
					warnx("No entry for %s in "
					    "section %s of the manual.",
					    *argv, search->sec);
				else
					warnx("No entry for %s in "
					    "the manual.", *argv);
				mandoc_msg_setrc(MANDOCLEVEL_BADARG);
				continue;
			}
			if (outmode != OUTMODE_ONE || resnsz == 1) {
				*res = mandoc_reallocarray(*res,
				    *ressz + resnsz, sizeof(**res));
				memcpy(*res + *ressz, resn,
				    sizeof(*resn) * resnsz);
				*ressz += resnsz;
				free(resn);
				resn = NULL;
				resnsz = 0;
				continue;
			}

			/* Search for the best section. */

			best_prio = 40;
			for (ib = i = 0; i < resnsz; i++) {
				sec = resn[i].file +
				    strlen(conf->manpath.paths[resn[i].ipath]);
				sec += strcspn(sec, "123456789");
				if (sec[0] == '\0')
					continue; /* No section at all. */
				prio = sec_prios[sec[0] - '1'];
				if (search->sec != NULL) {
					ssz = strlen(search->sec);
					if (strncmp(sec, search->sec, ssz) == 0)
						sec += ssz;
				} else
					sec++; /* Prefer without suffix. */
				if (*sec != '/')
					prio += 10; /* Wrong dir name. */
				if (search->sec != NULL) {
					ep = strchr(sec, '\0');
					if (ep - sec > 3 &&
					    strncmp(ep - 3, ".gz", 3) == 0)
						ep -= 3;
					if ((size_t)(ep - sec) < ssz + 3 ||
					    strncmp(ep - ssz, search->sec,
					     ssz) != 0)      /* Wrong file */
						prio += 20;  /* extension. */
				}
				if (prio >= best_prio)
					continue;
				best_prio = prio;
				ib = i;
			}
			*res = mandoc_reallocarray(*res, *ressz + 1,
			    sizeof(**res));
			memcpy(*res + (*ressz)++, resn + ib, sizeof(*resn));
			memset(resn + ib, 0, sizeof(*resn));
			mansearch_free(resn, resnsz);
			resn = NULL;
			resnsz = 0;
		}
	} else if (search->argmode != ARG_FILE) {
		/*
		 * apropos(1), whatis(1): Process the full search expression.
		 */
		if (mansearch(search, conf, argc, argv, res, ressz) == 0)
			usage(search->argmode);
		if (*ressz == 0) {
			warnx("nothing appropriate");
			mandoc_msg_setrc(MANDOCLEVEL_BADARG);
			// goto out;
			return 0;
		}
	} else {
		/*
		 * mandoc(1): Take command line arguments as file names.
		 */
		*ressz = argc > 0 ? argc : 1;
		*res = mandoc_calloc(*ressz, sizeof(**res));
		for (i = 0; i < *ressz; i++) {
			if (argc > 0)
				(*res)[i].file = mandoc_strdup(argv[i]);
			(*res)[i].ipath = SIZE_MAX;
			(*res)[i].form = FORM_SRC;
		}
	}

	return 1;
}

static void
usage(enum argmode argmode)
{
	switch (argmode) {
	case ARG_FILE:
		fputs("usage: mandoc [-ac] [-I os=name] "
		    "[-K encoding] [-mdoc | -man] [-O options]\n"
		    "\t      [-T output] [-W level] [file ...]\n", stderr);
		break;
	case ARG_NAME:
		fputs("usage: man [-acfhklw] [-C file] [-M path] "
		    "[-m path] [-S subsection]\n"
		    "\t   [[-s] section] name ...\n", stderr);
		break;
	case ARG_WORD:
		fputs("usage: whatis [-afk] [-C file] "
		    "[-M path] [-m path] [-O outkey] [-S arch]\n"
		    "\t      [-s section] name ...\n", stderr);
		break;
	case ARG_EXPR:
		fputs("usage: apropos [-afk] [-C file] "
		    "[-M path] [-m path] [-O outkey] [-S arch]\n"
		    "\t       [-s section] expression ...\n", stderr);
		break;
	}
	exit((int)MANDOCLEVEL_BADARG);
}

static void
glob_esc(char **dst, const char *src, const char *suffix)
{
	while (*src != '\0') {
		if (strchr("*?[", *src) != NULL)
			*(*dst)++ = '\\';
		*(*dst)++ = *src++;
	}
	while (*suffix != '\0')
		*(*dst)++ = *suffix++;
}

static void
fs_append(char **file, size_t filesz, int copy, size_t ipath,
    const char *sec, enum form form, struct manpage **res, size_t *ressz)
{
	struct manpage	*page;

	*res = mandoc_reallocarray(*res, *ressz + filesz, sizeof(**res));
	page = *res + *ressz;
	*ressz += filesz;
	for (;;) {
		page->file = copy ? mandoc_strdup(*file) : *file;
		page->names = NULL;
		page->output = NULL;
		page->bits = NAME_FILE & NAME_MASK;
		page->ipath = ipath;
		page->sec = (*sec >= '1' && *sec <= '9') ? *sec - '1' + 1 : 10;
		page->form = form;
		if (--filesz == 0)
			break;
		file++;
		page++;
	}
}

static int
fs_lookup(const struct mansearch *search, const struct manpaths *paths,
    size_t ipath, const char *sec, const char *arch, const char *name,
    struct manpage **res, size_t *ressz)
{
	char		 mandoc_db[PATH_MAX];
	struct stat	 sb;
	glob_t		 globinfo;
	char		*file, *cp, secnum[2];
	int		 globres;
	enum form	 form;

	const char *const slman = "/man";
	const char *const slash = "/";
	const char *const sglob = ".[01-9]*";
	const char *const dot   = ".";
	const char *const aster = "*";

	memset(&globinfo, 0, sizeof(globinfo));
	form = FORM_SRC;

	mandoc_asprintf(&file, "%s/man%s/%s.%s",
	    paths->paths[ipath], sec, name, sec);
	if (stat(file, &sb) != -1)
		goto found;
	free(file);

	mandoc_asprintf(&file, "%s/cat%s/%s.0",
	    paths->paths[ipath], sec, name);
	if (stat(file, &sb) != -1) {
		form = FORM_CAT;
		goto found;
	}
	free(file);

	if (arch != NULL) {
		mandoc_asprintf(&file, "%s/man%s/%s/%s.%s",
		    paths->paths[ipath], sec, arch, name, sec);
		if (stat(file, &sb) != -1)
			goto found;
		free(file);
	}

	cp = file = mandoc_malloc(strlen(paths->paths[ipath]) * 2 +
	    strlen(slman) + strlen(sec) * 2 + strlen(slash) +
	    strlen(name) * 2 + strlen(sglob) + 1);
	glob_esc(&cp, paths->paths[ipath], slman);
	glob_esc(&cp, sec, slash);
	glob_esc(&cp, name, sglob);
	*cp = '\0';
	globres = glob(file, 0, NULL, &globinfo);
	if (globres != 0 && globres != GLOB_NOMATCH)
		mandoc_msg(MANDOCERR_GLOB, 0, 0,
		    "%s: %s", file, strerror(errno));
	free(file);
	file = NULL;
	if (globres == 0)
		goto found;
	globfree(&globinfo);

	if (sec[1] != '\0' && *ressz == 0) {
		secnum[0] = sec[0];
		secnum[1] = '\0';
		cp = file = mandoc_malloc(strlen(paths->paths[ipath]) * 2 +
		    strlen(slman) + strlen(secnum) * 2 + strlen(slash) +
		    strlen(name) * 2 + strlen(dot) +
		    strlen(sec) * 2 + strlen(aster) + 1);
		glob_esc(&cp, paths->paths[ipath], slman);
		glob_esc(&cp, secnum, slash);
		glob_esc(&cp, name, dot);
		glob_esc(&cp, sec, aster);
		*cp = '\0';
		globres = glob(file, 0, NULL, &globinfo);
		if (globres != 0 && globres != GLOB_NOMATCH)
			mandoc_msg(MANDOCERR_GLOB, 0, 0,
			    "%s: %s", file, strerror(errno));
		free(file);
		file = NULL;
		if (globres == 0)
			goto found;
		globfree(&globinfo);
	}

	if (res != NULL || ipath + 1 != paths->sz)
		return -1;

	mandoc_asprintf(&file, "%s.%s", name, sec);
	globres = stat(file, &sb);
	free(file);
	return globres;

found:
	if (res == NULL)
		free(file);
	else if (file == NULL)
		fs_append(globinfo.gl_pathv, globinfo.gl_pathc, 1,
		    ipath, sec, form, res, ressz);
	else	/* Transfer ownership of file to res. */
		fs_append(&file, 1, 0, ipath, sec, form, res, ressz);
	globfree(&globinfo);

	mansearch_db_path(search->mandocdb_dir, mandoc_db, NULL,
	    paths->paths[ipath]);
	if (stat(mandoc_db, &sb) != -1)
		warnx("outdated %s lacks %s(%s) entry, run %s %s",
		    mandoc_db, name, sec,
		    BINM_MAKEWHATIS, paths->paths[ipath]);
	return 0;
}

static int
fs_search(const struct mansearch *cfg, const struct manpaths *paths,
	const char *name, struct manpage **res, size_t *ressz)
{
	const char *const sections[] =
	    {"1", "8", "6", "2", "3", "5", "7", "4", "9", "3p"};
	const size_t nsec = sizeof(sections)/sizeof(sections[0]);

	size_t		 ipath, isec;

	assert(cfg->argmode == ARG_NAME);
	if (res != NULL)
		*res = NULL;
	*ressz = 0;
	for (ipath = 0; ipath < paths->sz; ipath++) {
		if (cfg->sec != NULL) {
			if (fs_lookup(cfg, paths, ipath, cfg->sec, cfg->arch,
			    name, res, ressz) != -1 && cfg->firstmatch)
				return 0;
		} else {
			for (isec = 0; isec < nsec; isec++)
				if (fs_lookup(cfg, paths, ipath, sections[isec],
				    cfg->arch, name, res, ressz) != -1 &&
				    cfg->firstmatch)
					return 0;
		}
	}
	return -1;
}

/*
 * Output a single manpage.  Allocates the output if not already
 * allocated.
 */
static void
output_single_source(struct process *p, const struct roff_meta *meta)
{
	/*
	 * If the outdata is not allocated, allocate it now.  If it is
	 * already allocated and HTML, reset the HTML context.
	 */

	if (p->outst->outdata == NULL)
		outdata_alloc(p->outst, &p->conf->output);
	else if (p->outst->outtype == OUTT_HTML)
		html_reset(p->outst->outdata);

	/* Actually output, switching on mdoc/man input. */

	p->outst->had_output = 1;
	if (meta->macroset == MACROSET_MDOC) {
		switch (p->outst->outtype) {
		case OUTT_HTML:
			html_mdoc(p->outst->outdata, meta);
			break;
		case OUTT_TREE:
			tree_mdoc(p->outst->outdata, meta);
			break;
		case OUTT_MAN:
			man_mdoc(p->outst->outdata, meta);
			break;
		case OUTT_PDF:
		case OUTT_ASCII:
		case OUTT_UTF8:
		case OUTT_LOCALE:
		case OUTT_PS:
			terminal_mdoc(p->outst->outdata, meta);
			break;
		case OUTT_MARKDOWN:
			markdown_mdoc(p->outst->outdata, meta);
			break;
		default:
			break;
		}
	}
	if (meta->macroset == MACROSET_MAN) {
		switch (p->outst->outtype) {
		case OUTT_HTML:
			html_man(p->outst->outdata, meta);
			break;
		case OUTT_TREE:
			tree_man(p->outst->outdata, meta);
			break;
		case OUTT_MAN:
			mparse_copy(p->mp);
			break;
		case OUTT_PDF:
		case OUTT_ASCII:
		case OUTT_UTF8:
		case OUTT_LOCALE:
		case OUTT_PS:
			terminal_man(p->outst->outdata, meta);
			break;
		case OUTT_MARKDOWN:
			mandoc_msg(MANDOCERR_MAN_TMARKDOWN, 0, 0, NULL);
			break;
		default:
			break;
		}
	}
}

/*
 * Parse and output a single manpage.  This is a load-bearing part of
 * the entire man(1) tool!  Access result "i" in "p", opened as "fd",
 * and then parse the contents and print them to whatever output stream
 * is currently in use.
 */
static void
parse_and_output_single_source(struct process *p, int fd, size_t i)
{
	struct roff_meta *meta;
	const char	 *file = p->res[i].file;

	assert(fd >= 0);
	if (file == NULL)
		file = "<stdin>";

	mparse_readfd(p->mp, fd, file);
	if (fd != STDIN_FILENO)
		close(fd);

	/*
	 * With -Wstop and warnings or errors of at least the requested
	 * level, do not produce output.
	 */

	if (p->outst->wstop && mandoc_msg_getrc() != MANDOCLEVEL_OK)
		return;

	mandoc_xr_reset();
	meta = p->resmetas[i] = mparse_result_detach(p->mp);

	/*
	 * Include the manpath to be displayed only if it's passed in
	 * and enabled in our configuration.
	 */

	if (p->res[i].ipath < p->conf->manpath.sz &&
	    p->conf->output.manpath)
		meta->manpath = p->conf->manpath.paths[p->res[i].ipath];

	/* Execute the out device, if it exists. */

	output_single_source(p, meta);

	if (p->conf->output.tag != NULL &&
	    p->conf->output.tag_found == 0 &&
	    tag_exists(p->conf->output.tag))
		p->conf->output.tag_found = 1;

	if (mandoc_msg_getmin() < MANDOCERR_STYLE)
		check_xr(p->conf, &p->conf->basepath, p->startdir);
	else if (mandoc_msg_getmin() < MANDOCERR_WARNING)
		check_xr(p->conf, &p->conf->manpath, p->startdir);
}

/*
 * Like parse_and_output_single_source, but for raw "catman" pages.  It
 * just opens the file and echoes its contents to the output terminal
 * stream (p->outst->out).
 */
static void
parse_and_output_single_raw(struct process *p, int fd, int synopsis_only)
{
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

	/* XXX: is this necessary? */

	if (fflush(p->outst->out) == EOF) {
		mandoc_msg(MANDOCERR_FFLUSH, 0, 0, "%s", strerror(errno));
		goto done;
	}
	if ((stream = fdopen(fd, "r")) == NULL) {
		close(fd);
		mandoc_msg(MANDOCERR_FDOPEN, 0, 0, "%s", strerror(errno));
		goto done;
	}

	p->outst->had_output = 1;

	while ((len = getline(&line, &linesz, stream)) != -1) {
		lno++;
		cp = line;
		if (synopsis_only) {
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
			written = fwrite(cp, 1, len, p->outst->out);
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
	free(line);
	if (stream != NULL)
		fclose(stream);
}

/*
 * Parse (optionally) and output the single manpage at index "i" (so
 * p->res[i]).  This handles pre-parsed documents, source documents
 * (which must be parsed), and pre-formatted raw documents.
 */
static void
parse_and_output_single(struct process *p, size_t i)
{
	int	 fd = -1; /* document source (stdin or opened) */

	/* Open the document, or open the raw unformatted. */

	if (p->resmetas[i] == NULL) {
		mandoc_msg_setinfilename(p->res[i].file);
		if (p->res[i].file != NULL) {
			fd = mparse_open(p->mp, p->res[i].file);
			if (fd == -1) {
				mandoc_msg(p->res[i].ipath == SIZE_MAX ?
				    MANDOCERR_BADARG_BAD :
				    MANDOCERR_OPEN,
				    0, 0, "%s", strerror(errno));
				mandoc_msg_setinfilename(NULL);
				return;
			}
		} else
			fd = STDIN_FILENO;
	}

	/*
	 * Conditionally open our output so that we can write a
	 * separator between terminal-based manpages.  FIXME: if we're
	 * writing multiple manpages into, say, HTML, we shouldn't be
	 * closing out the document between them.  It should all come
	 * out as one document.
	 */

	if (p->outst->had_output && p->outst->outtype <= OUTT_UTF8) {
		if (p->outst->outdata == NULL)
			outdata_alloc(p->outst, &p->conf->output);
		terminal_sepline(p->outst->outdata);
	}

	/* Either route to parse/outputting the source, or the raw. */

	/*
	 * FIXME: catman pages should have a roff_meta to pass to
	 * libpager for formatting AND to update p->outst->outdata with
	 * the current output line number.  However, in this design,
	 * that will also mean that they need a parse buffer for quick
	 * outputting.  This makes sense: we'll want eventually to cache
	 * the output because of the ANSI/BS-encoding conversion.
	 */

	if (p->resmetas[i] != NULL) {
		assert(fd == -1);
		output_single_source(p, p->resmetas[i]);
	} else if (p->res[i].form == FORM_SRC) {
		assert(fd != -1);
		parse_and_output_single_source(p, fd, i);
	} else {
		assert(fd != -1);
		parse_and_output_single_raw(p, fd,
		    p->conf->output.synopsisonly);
	}

	/* Clean up. */

	if (ferror(p->outst->out)) {
		/*
		 * If we have errors, the caller will (conditionally)
		 * catch the error state and discontinue further
		 * processing.
		 */
		if (p->outst->tag_files != NULL) {
			mandoc_msg(MANDOCERR_WRITE, 0, 0, "%s: %s",
			    p->outst->tag_files->ofn, strerror(errno));
			term_tag_unlink();
			p->outst->tag_files = NULL;
		} else
			mandoc_msg(MANDOCERR_WRITE, 0, 0, "%s",
			    strerror(errno));
	}

	mandoc_msg_setinfilename(NULL);
}

/*
 * Parse and output all results in "p", optionally with constraints
 * given in "req" from libpager.  This function can be called any number
 * of times to refresh output.  If at any point errors occur during
 * parsing, the function will simply stop processing and stash the error
 * in the global return code. 
 */
static void
parse_and_output(struct process *p, struct libpager_update *req)
{
	size_t		 i, ipath;

	/* Request comes with a new visible width. */

	if (req != NULL)
		p->conf->output.width_visible = req->width;

	/* Reset amount of output. */

	p->outst->had_output = 0;

	for (i = 0; i < p->ressz; i++) {
		/*
		 * Outside ARG_FILE mode (and only if parsing), change
		 * to the manpath such that roff(7) .so requests work.
		 * In ARG_FILE mode, command line arguments may be
		 * relative file names, so return to the initial working
		 * directory if check_xr() is in use.  Do this on a
		 * best-effort basis.  Even in case of failure, some
		 * functionality may still work.
		 */

		if (p->resmetas[i] == NULL) {
			mparse_reset(p->mp);
			if ((ipath = p->res[i].ipath) != SIZE_MAX)
				(void)chdir(p->conf->manpath.paths[ipath]);
			else if (p->startdir != -1)
				(void)fchdir(p->startdir);
		}

		parse_and_output_single(p, i);
		if (p->outst->wstop &&
		    mandoc_msg_getrc() != MANDOCLEVEL_OK)
			break;
	}

	/*
	 * Is there a request for data coming from libpager?  If so,
	 * satisfy it now before freeing the output data.  In case this
	 * was only called (only) with a catman, outdata will be NULL.
	 */

	if (req != NULL) {
		assert(p->outst->outtype <= OUTT_UTF8);
		if (p->outst->outdata != NULL)
			terminal_detach_pages(p->outst->outdata,
			    &req->pages, &req->pagesz);
	}

	outdata_free(p->outst);
}

static int
parse_and_output_libpager(void *arg, struct libpager_update *req)
{
	struct process	*p = arg;

	/* Clear whatever's currently in the buffer. */

	rewind(p->outst->out);
	if (fflush(p->outst->out) == EOF)
		return -1;

	/* Parse into the buffer, then flush. */

	parse_and_output(p, req);

	if (p->outst->wstop && mandoc_msg_getrc() != MANDOCLEVEL_OK)
		return -1;

	if (fputc('\n', p->outst->out) == EOF ||
	    fflush(p->outst->out) == EOF)
		return -1;

	/* Set data. */

	req->content = p->outst->memstream;
	req->contentsz = p->outst->memstream_size;
	return 0;
}

/*
 * Using global mandoc_xr_get(), check all links for whether they appear
 * in the passed-in paths.  This inherits the dbdir from "conf" for
 * looking up in mandoc.db; however, if it were so stipulated, the dbdir
 * databases are NOT autogenerated by this function.
 *
 * This function should be passed the "basepath" directories (from
 * MANPATH_BASE, not user-tunable) if -Wbase is passed as the warning
 * level.  Otherwise, it should be passed the "manpath" directories,
 * which are user overridable.
 */
static void
check_xr(const struct manconf *conf, struct manpaths *paths,
    int startdir)
{
	struct manconf		 manconf;
	struct mansearch	 search;
	struct mandoc_xr	*xr;
	size_t			 sz;

	memset(&manconf, 0, sizeof(struct manconf));
	manconf.manpath = *paths;

	memset(&search, 0, sizeof(struct mansearch));
	search.mandocdb_dir = conf->dbdir;
	/* Do not inherit dbdir_autogen: this shouldn't regenerate. */

	for (xr = mandoc_xr_get(); xr != NULL; xr = xr->next) {
		if (xr->line == -1)
			continue;
		search.arch = NULL;
		search.sec = xr->sec;
		search.outkey = NULL;
		search.argmode = ARG_NAME;
		search.firstmatch = 1;
		if (mansearch(&search, &manconf, 1, &xr->name, NULL, &sz))
			continue;
		if (startdir != -1)
			(void)fchdir(startdir);
		if (fs_search(&search, paths, xr->name, NULL, &sz) != -1)
			continue;
		if (xr->count == 1)
			mandoc_msg(MANDOCERR_XR_BAD, xr->line,
			    xr->pos + 1, "Xr %s %s", xr->name, xr->sec);
		else
			mandoc_msg(MANDOCERR_XR_BAD, xr->line,
			    xr->pos + 1, "Xr %s %s (%d times)",
			    xr->name, xr->sec, xr->count);
	}
}

/*
 * Allocate possible output media.
 * Must be followed by outdata_free().
 */
static void
outdata_alloc(struct outstate *outst, struct manoutput *outconf)
{
	struct manoutput mdopts;

	assert(outst != NULL);

	switch (outst->outtype) {
	case OUTT_HTML:
		outst->outdata = html_alloc(outconf);
		break;
	case OUTT_MARKDOWN:
		/*
		 * Don't use any passed-in options: this is only used
		 * for equations and tables.
		 */
		memset(&mdopts, 0, sizeof(struct manoutput));
		mdopts.encoding = (char *)"none";
		outst->outdata = utf8_alloc(outst->out, &mdopts);
		break;
	case OUTT_UTF8:
		outst->outdata = utf8_alloc(outst->out, outconf);
		break;
	case OUTT_LOCALE:
		outst->outdata = locale_alloc(outst->out, outconf);
		break;
	case OUTT_ASCII:
		outst->outdata = ascii_alloc(outst->out, outconf);
		break;
	case OUTT_PDF:
		outst->outdata = pdf_alloc(outconf);
		break;
	case OUTT_PS:
		outst->outdata = ps_alloc(outconf);
		break;
	default:
		break;
	}
}

/*
 * Free allocations made in outdata_alloc().
 */
static void
outdata_free(struct outstate *outst)
{
	assert(outst != NULL);
	if (outst->outdata == NULL)
		return;

	switch (outst->outtype) {
	case OUTT_HTML:
		html_free(outst->outdata);
		break;
	case OUTT_MARKDOWN:
	case OUTT_UTF8:
	case OUTT_LOCALE:
	case OUTT_ASCII:
		ascii_free(outst->outdata);
		break;
	case OUTT_PDF:
	case OUTT_PS:
		pspdf_free(outst->outdata);
		break;
	default:
		break;
	}

	outst->outdata = NULL;
}

static int
woptions(char *arg, enum mandoc_os *os_e, int *wstop)
{
	char		*v, *o;
	const char	*toks[11];

	toks[0] = "stop";
	toks[1] = "all";
	toks[2] = "base";
	toks[3] = "style";
	toks[4] = "warning";
	toks[5] = "error";
	toks[6] = "unsupp";
	toks[7] = "fatal";
	toks[8] = "openbsd";
	toks[9] = "netbsd";
	toks[10] = NULL;

	while (*arg) {
		o = arg;
		switch (getsubopt(&arg, (char * const *)toks, &v)) {
		case 0:
			*wstop = 1;
			break;
		case 1:
		case 2:
			mandoc_msg_setmin(MANDOCERR_BASE);
			break;
		case 3:
			mandoc_msg_setmin(MANDOCERR_STYLE);
			break;
		case 4:
			mandoc_msg_setmin(MANDOCERR_WARNING);
			break;
		case 5:
			mandoc_msg_setmin(MANDOCERR_ERROR);
			break;
		case 6:
			mandoc_msg_setmin(MANDOCERR_UNSUPP);
			break;
		case 7:
			mandoc_msg_setmin(MANDOCERR_BADARG);
			break;
		case 8:
			mandoc_msg_setmin(MANDOCERR_BASE);
			*os_e = MANDOC_OS_OPENBSD;
			break;
		case 9:
			mandoc_msg_setmin(MANDOCERR_BASE);
			*os_e = MANDOC_OS_NETBSD;
			break;
		default:
			mandoc_msg(MANDOCERR_BADARG_BAD, 0, 0, "-W %s", o);
			return -1;
		}
	}
	return 0;
}

/*
 * Find "prog" in the PATH command line.  If found, return the allocated
 * memory for its absolute path into "cmd"; otherwise, this is set to
 * NULL. Returns -1 on failure, 0 on success.  On success, "cmd" can
 * still be set to NULL if there was no matching filename in the PATH.
 */
static int
find_prog(const char *prog, char **cmd)
{
	char	*path, *dir;

	*cmd = NULL;
	if ((path = getenv("PATH")) == NULL || *path == '\0') {
		mandoc_msg(MANDOCERR_PATH, 0, 0,
		    "cannot search for \"%s\" in empty PATH",
		    prog);
		return -1;
	}
	path = mandoc_strdup(path);
	for (dir = strtok(path, ":"); dir; dir = strtok(NULL, ":")) {
		mandoc_asprintf(cmd, "%s/%s", dir, prog);
		if (access(*cmd, X_OK) == 0) {
			free(path);
			return 0;
		}
		free(*cmd);
		*cmd = NULL;
	}
	free(path);
	return 0;
}

/*
 * First, find the pager that's going to be used: -P overrides MANPAGER
 * overrides the default "less".  Then allocate the command-line
 * arguments to be passed to the pager by setting its arguments into
 * "outst".  Returns -1 on failure, 0 on success.
 */
static int
configure_pager(struct outstate *outst, const char *defpager)
{
	const char	*cp,
	      		*pager; /* the pager command line string */
	char		*path; /* pager absolute path or NULL */
	size_t		 len;
	int		 i;

	/* The default pager (-P) overrides MANPAGER. */

	pager = defpager != NULL ? defpager : getenv("MANPAGER");

	if (pager == NULL || *pager == '\0')
		pager = getenv("PAGER");
	if (pager == NULL || *pager == '\0')
		pager = "less";

	if (strcmp(pager, "mandoc") == 0) {
		outst->use_pager = -1;
		return 0;
	}

	/* Count the arguments on the pager command line. */

	outst->argc = 0;
	cp = pager;
	while (*cp != '\0') {
		len = strcspn(cp, " ");
		outst->argc++;
		cp += len;
		while (*cp == ' ')
			cp++;
	}

	/*
	 * Allocate the pager command line.
	 * The six additional pointers are:
	 * -T tagfilename  -t tag_target  outfilename NULL
	 */

	outst->argv = mandoc_calloc(outst->argc + 6, sizeof(char *));
	i = 0;
	cp = pager;
	while (*cp != '\0') {
		len = strcspn(cp, " ");
		outst->argv[i++] = mandoc_strndup(cp, len);
		cp += len;
		while (*cp == ' ')
			cp++;
	}
	outst->argv[i] = NULL;
	assert(i == outst->argc);

	/* Use the PATH to find the pager executable. */

	if (outst->argv[0][0] != '/') {
		if (find_prog(outst->argv[0], &path) == -1)
			return -1;
		if (path != NULL) {
			free(outst->argv[0]);
			outst->argv[0] = path;
		}
	}
	if (outst->argv[0][0] != '/') {
		mandoc_msg(MANDOCERR_PATH, 0, 0,
		    "pager \"%s\" not found in PATH", outst->argv[0]);
		return -1;
	}

	/* Conditionally unveil() the absolute path. */

#if HAVE_UNVEIL
	if (unveil(outst->argv[0], "x") == -1) {
		mandoc_msg(MANDOCERR_UNVEIL, 0, 0, "%s: %s",
		    outst->argv[0], strerror(errno));
		return -1;
	}
#endif
	return 0;
}

/*
 * Wait until moved to the foreground,
 * then fork the pager and wait for the user to close it.
 */
static void
run_pager(struct outstate *outst, char *tag_target)
{
	int	 signum, status;
	pid_t	 man_pgid, tc_pgid;
	pid_t	 pager_pid, wait_pid;

	man_pgid = getpgid(0);
	outst->tag_files->tcpgid =
	    man_pgid == getpid() ? getpgid(getppid()) : man_pgid;
	pager_pid = 0;
	signum = SIGSTOP;

	for (;;) {
		/* Stop here until moved to the foreground. */

		tc_pgid = tcgetpgrp(STDOUT_FILENO);
		if (tc_pgid != man_pgid) {
			if (tc_pgid == pager_pid) {
				(void)tcsetpgrp(STDOUT_FILENO, man_pgid);
				if (signum == SIGTTIN)
					continue;
			} else
				outst->tag_files->tcpgid = tc_pgid;
			kill(0, signum);
			continue;
		}

		/* Once in the foreground, activate the pager. */

		if (pager_pid) {
			(void)tcsetpgrp(STDOUT_FILENO, pager_pid);
			kill(pager_pid, SIGCONT);
		} else
			pager_pid = spawn_pager(outst, tag_target);

		/* Wait for the pager to stop or exit. */

		while ((wait_pid = waitpid(pager_pid, &status,
		    WUNTRACED)) == -1 && errno == EINTR)
			continue;

		if (wait_pid == -1) {
			mandoc_msg(MANDOCERR_WAIT, 0, 0,
			    "%s", strerror(errno));
			break;
		}
		if (!WIFSTOPPED(status))
			break;

		signum = WSTOPSIG(status);
	}
}

static pid_t
spawn_pager(struct outstate *outst, char *tag_target)
{
	const struct timespec timeout = { 0, 100000000 };  /* 0.1s */
	char		*cp;
#if HAVE_LESS_T
	size_t		 cmdlen;
#endif
	int		 use_ofn;
	pid_t		 pager_pid;

	assert(outst->tag_files->ofd == -1);
	assert(outst->tag_files->tfs == NULL);

	/* For less(1), use tag file, if applicable. */

	use_ofn = 1;
#if HAVE_LESS_T
	if (*outst->tag_files->tfn != '\0' &&
	    (cmdlen = strlen(outst->argv[0])) >= 4) {
		cp = outst->argv[0] + cmdlen - 4;
		if (strcmp(cp, "less") == 0) {
			outst->argv[outst->argc++] = mandoc_strdup("-T");
			outst->argv[outst->argc++] =
			    mandoc_strdup(outst->tag_files->tfn);
			if (tag_target != NULL) {
				outst->argv[outst->argc++] =
				    mandoc_strdup("-t");
				outst->argv[outst->argc++] =
				    mandoc_strdup(tag_target);
				use_ofn = 0;
			}
		}
	}
#endif
	if (use_ofn) {
		if (outst->outtype == OUTT_HTML && tag_target != NULL)
			mandoc_asprintf(&outst->argv[outst->argc],
			    "file://%s#%s", outst->tag_files->ofn,
			    tag_target);
		else
			outst->argv[outst->argc] =
			    mandoc_strdup(outst->tag_files->ofn);
		outst->argc++;
	}
	outst->argv[outst->argc] = NULL;

	switch (pager_pid = fork()) {
	case -1:
		mandoc_msg(MANDOCERR_FORK, 0, 0, "%s", strerror(errno));
		exit(mandoc_msg_getrc());
	case 0:
		break;
	default:
		while (outst->argc > 0)
			free(outst->argv[--outst->argc]);
		(void)setpgid(pager_pid, 0);
		(void)tcsetpgrp(STDOUT_FILENO, pager_pid);

#if HAVE_PLEDGE
		/* Needed for term_tag_unlink(). */
		if (pledge("stdio cpath tty proc", NULL) == -1) {
			mandoc_msg(MANDOCERR_PLEDGE, 0, 0,
			    "%s", strerror(errno));
			exit(mandoc_msg_getrc());
		}
#endif
		outst->tag_files->pager_pid = pager_pid;
		return pager_pid;
	}

	/*
	 * The child process becomes the pager.
	 * Do not start it before controlling the terminal.
	 */

	while (tcgetpgrp(STDOUT_FILENO) != getpid())
		nanosleep(&timeout, NULL);

	execv(outst->argv[0], outst->argv);
	mandoc_msg(MANDOCERR_EXEC, 0, 0, "%s: %s",
	    outst->argv[0], strerror(errno));
	_exit(mandoc_msg_getrc());
}
