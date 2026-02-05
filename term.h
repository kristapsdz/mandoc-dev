/* $Id: term.h,v 1.140 2026/01/07 08:23:23 schwarze Exp $ */
/*
 * Copyright (c) 2011-2015, 2017, 2019, 2021, 2022, 2025, 2026
 *               Ingo Schwarze <schwarze@openbsd.org>
 * Copyright (c) 2008, 2009, 2010, 2011 Kristaps Dzonsons <kristaps@bsd.lv>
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

enum	termenc {
	TERMENC_ASCII, /* ascii encoding */
	TERMENC_LOCALE, /* locale-specific */
	TERMENC_UTF8 /* utf-8 */
};

enum	termtype {
	TERMTYPE_CHAR, /* terminal */
	TERMTYPE_PS, /* postscript */
	TERMTYPE_PDF /* pdf */
};

enum	termfont {
	TERMFONT_NONE = 0, /* no a.k.a. Roman font */
	TERMFONT_BOLD, /* bold */
	TERMFONT_UNDER, /* underline */
	TERMFONT_ITALIC, /* italic */
	TERMFONT_BI, /* bold-italic */
	TERMFONT_CR, /* constant-width roman */
	TERMFONT_CI, /* constant-width italic */
	TERMFONT_CB, /* constant-width bold */
	TERMFONT__MAX
};

/*
 * Control bits used for communicating with the terminal drivers.  These
 * refer from the bit position from the high-order bit.
 */
enum	termbits {
	TERMBITS_SET = 0, /* required for any control code */
	TERMBITS_COLOUR,
	TERMBITS_BOLD,
	TERMBITS_UNDER,
	TERMBITS_ITALIC,
	TERMBITS_BI,
	TERMBITS_CR,
	TERMBITS_CI,
	TERMBITS_CB,
	TERMBITS_URL,
	TERMBITS_URL_START,
	TERMBITS_URL_END,
};

/*
 * Test a single control bit (without setting the control code bit as
 * well).
 */
#define	TERMBIT_SET_SINGLE(_termbit) \
	(1u << (31u - (unsigned char)(_termbit)))

/*
 * Test whether a single control bit is set (without checking whether
 * the control code bit is set as well).
 */
#define	TERMBIT_ISSET_SINGLE(_value, _termbit) \
	(((_value) >> (31u - (unsigned char)(_termbit))) & 1u)

/* Set a uint32_t to be a control code with the given bit. */
#define	TERMBIT_SET(_termbit) \
	(TERMBIT_SET_SINGLE(TERMBITS_SET) | \
	 TERMBIT_SET_SINGLE((_termbit)))

/* Test whether a uint32_t is a control code with the given bit. */
#define	TERMBIT_ISSET(_value, _termbit) \
	(TERMBIT_ISSET_SINGLE((_value), TERMBITS_SET) && \
	 TERMBIT_ISSET_SINGLE((_value), (_termbit)))

/* Test whether a uint32_t is a control code. */
#define	TERMBIT_ACTIVE(_value) \
	TERMBIT_ISSET_SINGLE((_value), TERMBITS_SET)

/*
 * ANSI colour mode: old ANSI (16 colours), ANSI256 (256), and RGB
 * TrueColor (24bit).
 */
enum	termcmode {
	TERMCMODE_ANSI,
	TERMCMODE_ANSI256,
	TERMCMODE_RGB,
};

/*
 * These are parts of a document which may be given a colour.  They are
 * either generalised between mdoc(7) and man(7) (e.g., a section), or
 * specific to a mode (e.g., a flag).
 */
enum	termcable {
	TERMCABLE_HEAD,			/* Document head */
	TERMCABLE_FOOT,			/* Document foot */
	TERMCABLE_SECTION,		/* SH, Sh */
	TERMCABLE_SUBSECTION,		/* SS, Ss */
	TERMCABLE_NAME,			/* Nm (mdoc) */
	TERMCABLE_FLAG,			/* Fl (mdoc) */
	TERMCABLE_VARIABLE,		/* Vt (mdoc) */
	TERMCABLE_FUNCTION,		/* Fo, Fn (mdoc) */
	TERMCABLE_FUNCTIONTYPE,		/* Ft (mdoc) */
	TERMCABLE_ARGUMENT,		/* Ar (mdoc) */
	TERMCABLE_COMMAND,		/* Cm (mdoc) */
	TERMCABLE_MANPAGE,		/* Xr (mdoc), MR (man) */
};

struct	eqn_box;
struct	roff_meta;
struct	roff_node;
struct	tbl_span;
struct	termp;

typedef void	(*term_margin)(struct termp *, const struct roff_meta *);

struct	termp_col {
	uint32_t	 *buf;		/* Output buffer. */
	size_t		  maxcols;	/* Allocated bytes in buf. */
	size_t		  lastcol;	/* Last byte in buf. */
	size_t		  col;		/* Byte in buf to be written. */
	size_t		  rmargin;	/* Current right margin [BU]. */
	size_t		  offset;	/* Current left margin [BU]. */
	size_t		  taboff;	/* Offset for literal tabs [BU]. */
};

struct	termp_clr {
	enum termcable	 type;		/* What node types are colourable. */
	int		 cls;		/* Its enum roff_type or -1 for all */
	union {
		uint8_t	 rgb[3];	/* The colour to use. */
		uint8_t	 ansi;		/* The ANSI colour code. */
		uint8_t	 ansi256;	/* The ANSI 256 colour code. */
	} clr;
	enum termcmode	 mode;		/* Which clr union to use. */
};

/* Forward declarations. */
struct	termp_ps;
struct	termp_ascii;

struct	termp {
	struct rofftbl	  tbl;		/* Table configuration. */
	struct termp_col *tcols;	/* Array of table columns. */
	struct termp_col *tcol;		/* Current table column. */
	size_t		  maxtcol;	/* Allocated table columns. */
	size_t		  lasttcol;	/* Last column currently used. */
	size_t		  line;		/* Current output line number. */
	size_t		  defindent;	/* Default indent for text [EN]. */
					/* Line lengths in basic units: */
	size_t		  defrmargin;	/* ... as set by -O width / paper */
	size_t		  lastrmargin;	/* ... before the last .ll request */
	size_t		  maxrmargin;	/* ... as set by .ll / setwidth() */
	size_t		  col;		/* Byte position in buf. */
	size_t		  viscol;	/* Width of the current line [BU]. */
	size_t		  trailspace;	/* Whitespace after field [EN]. */
	size_t		  minbl;	/* Whitespace before field [EN]. */
	int		  synopsisonly; /* Print the synopsis only. */
	int		  ti;		/* Temporary indent for line [BU]. */
	int		  skipvsp;	/* Vertical space to skip. */
	int		  flags;
#define	TERMP_SENTENCE	 (1 << 0)	/* Space before a sentence. */
#define	TERMP_NOSPACE	 (1 << 1)	/* No space before words. */
#define	TERMP_NONOSPACE	 (1 << 2)	/* No space (no autounset). */
#define	TERMP_NBRWORD	 (1 << 3)	/* Make next word nonbreaking. */
#define	TERMP_KEEP	 (1 << 4)	/* Keep words together. */
#define	TERMP_PREKEEP	 (1 << 5)	/* ...starting with the next one. */
#define	TERMP_BACKAFTER	 (1 << 6)	/* Back up after next character. */
#define	TERMP_BACKBEFORE (1 << 7)	/* Back up before next character. */
#define	TERMP_NOBREAK	 (1 << 8)	/* See term_flushln(). */
#define	TERMP_BRTRSP	 (1 << 9)	/* See term_flushln(). */
#define	TERMP_BRIND	 (1 << 10)	/* See term_flushln(). */
#define	TERMP_HANG	 (1 << 11)	/* See term_flushln(). */
#define	TERMP_NOPAD	 (1 << 12)	/* See term_flushln(). */
#define	TERMP_NOSPLIT	 (1 << 13)	/* Do not break line before .An. */
#define	TERMP_SPLIT	 (1 << 14)	/* Break line before .An. */
#define	TERMP_NONEWLINE	 (1 << 15)	/* No line break in nofill mode. */
#define	TERMP_BRNEVER	 (1 << 16)	/* Don't even break at maxrmargin. */
#define	TERMP_NOBUF	 (1 << 17)	/* Bypass output buffer. */
#define	TERMP_NEWMC	 (1 << 18)	/* No .mc printed yet. */
#define	TERMP_ENDMC	 (1 << 19)	/* Next break ends .mc mode. */
#define	TERMP_MULTICOL	 (1 << 20)	/* Multiple column mode. */
#define	TERMP_CENTER	 (1 << 21)	/* Center output lines. */
#define	TERMP_RIGHT	 (1 << 22)	/* Adjust to the right margin. */
	enum termtype	  type;		/* Terminal, PS, or PDF. */
	enum termenc	  enc;		/* Type of encoding. */
	enum termfont	  fontl;	/* Last font set. */
	enum termfont	 *fontq;	/* Symmetric fonts. */
	int		  fontsz;	/* Allocated size of font stack */
	int		  fonti;	/* Index of font stack. */
	int		  fontibi;	/* Map font I to BI. */
	size_t	     	 *colourq;	/* Colour stack. */
	int		  coloursz;	/* Allocated size of colour stack */
	int		  colouri;	/* Index of colour stack. */
	const char       *url;          /* Active URL being printed. */
	term_margin	  headf;	/* invoked to print head */
	term_margin	  footf;	/* invoked to print foot */
	void		(*letter)(struct termp *, uint32_t);
	void		(*begin)(struct termp *);
	void		(*end)(struct termp *);
	void		(*endline)(struct termp *, int);
	void		(*advance)(struct termp *, size_t);
	void		(*setwidth)(struct termp *, int, size_t);
	size_t		(*getwidth)(const struct termp *, uint32_t, uint32_t);
	int		(*hspan)(const struct termp *,
				const struct roffsu *);
	const void	 *argf;		/* arg for headf/footf */
	const char	 *mc;		/* Margin character. */
	struct termp_clr *colourlist;	/* Map of colours. */
	size_t		  colourlistsz;	/* Number of colour maps. */
	union {
		struct termp_ps	 *ps;
		struct termp_ascii *ascii;
	};
};


const char	 *ascii_uc2str(int);

void		  roff_term_pre(struct termp *, const struct roff_node *);

void		  term_eqn(struct termp *, const struct eqn_box *);
void		  term_tbl(struct termp *, const struct tbl_span *);
void		  term_free(struct termp *);
void		  term_setcol(struct termp *, size_t);
void		  term_newln(struct termp *);
void		  term_vspace(struct termp *);
void		  term_word(struct termp *, const char *);
void		  term_flushln(struct termp *);
void		  term_begin(struct termp *, term_margin,
			term_margin, const struct roff_meta *);
void		  term_end(struct termp *);

void		  term_setwidth(struct termp *, const char *);
int		  term_hspan(const struct termp *, const struct roffsu *);
int		  term_vspan(const struct termp *, const struct roffsu *);
size_t		  term_strlen(const struct termp *, const char *, enum termfont);
size_t		  term_len(const struct termp *, size_t);

void		  term_tab_set(const struct termp *, const char *);
void		  term_tab_ref(struct termp *);
size_t		  term_tab_next(size_t);
void		  term_tab_free(void);

int		  term_ansi_init_colour(struct termp *, const char *, const char *);
int		  term_ansi_init_osc8(struct termp *, int);
void		  term_ansi_colourpopq(struct termp *, int);
size_t            term_ansi_colourset(enum termcable, struct termp *, int);

void		  term_fontpush(struct termp *, enum termfont);
void		  term_fontpop(struct termp *);
void		  term_fontpopq(struct termp *, int);
void		  term_fontrepl(struct termp *, enum termfont);
void		  term_fontlast(struct termp *);
