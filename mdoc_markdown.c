/* $Id: mdoc_markdown.c,v 1.41 2026/10/11 21:56:12 schwarze Exp $ */
/*
 * Copyright (c) 2017,2018,2020,2025,2026 Ingo Schwarze <schwarze@openbsd.org>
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
 * Markdown formatter for mdoc(7) used by mandoc(1).
 */
#include "config.h"

#include <sys/types.h>

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if HAVE_WCHAR
#include <wchar.h>
#endif

#include "mandoc_aux.h"
#include "mandoc.h"
#include "roff.h"
#include "mdoc.h"
#include "main.h"
#include "manconf.h"
#include "out.h"
#include "term.h"
#include "tbl.h"
#include "markdown.h"

struct	md {
	struct termp	 *ascii; /* passed-in utf8_alloc() */
	struct markdownp  p;
};

struct	md_act {
	int		(*cond)(struct md *, struct roff_node *);
	int		(*pre)(struct md *, struct roff_node *);
	void		(*post)(struct md *, struct roff_node *);
	const char	 *prefix; /* pre-node string constant */
	const char	 *suffix; /* post-node string constant */
};

static	void	 md_nodelist(struct md *, struct roff_node *);
static	void	 md_node(struct md *, struct roff_node *);

static	int	 md_cond_head(struct md *, struct roff_node *);
static	int	 md_cond_body(struct md *, struct roff_node *);

static	int	 md_pre_abort(struct md *, struct roff_node *);
static	int	 md_pre_raw(struct md *, struct roff_node *);
static	int	 md_pre_word(struct md *, struct roff_node *);
static	int	 md_pre_skip(struct md *, struct roff_node *);
static	void	 md_pre_syn(struct md *, struct roff_node *);
static	int	 md_pre_An(struct md *, struct roff_node *);
static	int	 md_pre_Ap(struct md *, struct roff_node *);
static	int	 md_pre_Bd(struct md *, struct roff_node *);
static	int	 md_pre_Bk(struct md *, struct roff_node *);
static	int	 md_pre_Bl(struct md *, struct roff_node *);
static	int	 md_pre_D1(struct md *, struct roff_node *);
static	int	 md_pre_Dl(struct md *, struct roff_node *);
static	int	 md_pre_En(struct md *, struct roff_node *);
static	int	 md_pre_Eo(struct md *, struct roff_node *);
static	int	 md_pre_Fa(struct md *, struct roff_node *);
static	int	 md_pre_Fd(struct md *, struct roff_node *);
static	int	 md_pre_Fn(struct md *, struct roff_node *);
static	int	 md_pre_Fo(struct md *, struct roff_node *);
static	int	 md_pre_In(struct md *, struct roff_node *);
static	int	 md_pre_It(struct md *, struct roff_node *);
static	int	 md_pre_Lk(struct md *, struct roff_node *);
static	int	 md_pre_Mt(struct md *, struct roff_node *);
static	int	 md_pre_Nd(struct md *, struct roff_node *);
static	int	 md_pre_Nm(struct md *, struct roff_node *);
static	int	 md_pre_No(struct md *, struct roff_node *);
static	int	 md_pre_Ns(struct md *, struct roff_node *);
static	int	 md_pre_Pp(struct md *, struct roff_node *);
static	int	 md_pre_Rs(struct md *, struct roff_node *);
static	int	 md_pre_Sh(struct md *, struct roff_node *);
static	int	 md_pre_Sm(struct md *, struct roff_node *);
static	int	 md_pre_Vt(struct md *, struct roff_node *);
static	int	 md_pre_Xr(struct md *, struct roff_node *);
static	int	 md_pre__R(struct md *, struct roff_node *);
static	int	 md_pre__T(struct md *, struct roff_node *);
static	int	 md_pre_br(struct md *, struct roff_node *);

static	void	 md_post_raw(struct md *, struct roff_node *);
static	void	 md_post_word(struct md *, struct roff_node *);
static	void	 md_post_pc(struct md *, struct roff_node *);
static	void	 md_post_Bk(struct md *, struct roff_node *);
static	void	 md_post_Bl(struct md *, struct roff_node *);
static	void	 md_post_D1(struct md *, struct roff_node *);
static	void	 md_post_En(struct md *, struct roff_node *);
static	void	 md_post_Eo(struct md *, struct roff_node *);
static	void	 md_post_Fa(struct md *, struct roff_node *);
static	void	 md_post_Fd(struct md *, struct roff_node *);
static	void	 md_post_Fl(struct md *, struct roff_node *);
static	void	 md_post_Fn(struct md *, struct roff_node *);
static	void	 md_post_Fo(struct md *, struct roff_node *);
static	void	 md_post_In(struct md *, struct roff_node *);
static	void	 md_post_It(struct md *, struct roff_node *);
static	void	 md_post_Lb(struct md *, struct roff_node *);
static	void	 md_post_Nm(struct md *, struct roff_node *);
static	void	 md_post_Pf(struct md *, struct roff_node *);
static	void	 md_post_Vt(struct md *, struct roff_node *);
static	void	 md_post__T(struct md *, struct roff_node *);

static	const struct md_act md_acts[MDOC_MAX - MDOC_Dd] = {
	{ NULL, NULL, NULL, NULL, NULL }, /* Dd */
	{ NULL, NULL, NULL, NULL, NULL }, /* Dt */
	{ NULL, NULL, NULL, NULL, NULL }, /* Os */
	{ NULL, md_pre_Sh, NULL, NULL, NULL }, /* Sh */
	{ NULL, md_pre_Sh, NULL, NULL, NULL }, /* Ss */
	{ NULL, md_pre_Pp, NULL, NULL, NULL }, /* Pp */
	{ md_cond_body, md_pre_D1, md_post_D1, NULL, NULL }, /* D1 */
	{ md_cond_body, md_pre_Dl, md_post_D1, NULL, NULL }, /* Dl */
	{ md_cond_body, md_pre_Bd, md_post_D1, NULL, NULL }, /* Bd */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ed */
	{ md_cond_body, md_pre_Bl, md_post_Bl, NULL, NULL }, /* Bl */
	{ NULL, NULL, NULL, NULL, NULL }, /* El */
	{ NULL, md_pre_It, md_post_It, NULL, NULL }, /* It */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Ad */
	{ NULL, md_pre_An, NULL, NULL, NULL }, /* An */
	{ NULL, md_pre_Ap, NULL, NULL, NULL }, /* Ap */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Ar */
	{ NULL, md_pre_raw, md_post_raw, "**", "**" }, /* Cd */
	{ NULL, md_pre_raw, md_post_raw, "**", "**" }, /* Cm */
	{ NULL, md_pre_raw, md_post_raw, "`", "`" }, /* Dv */
	{ NULL, md_pre_raw, md_post_raw, "`", "`" }, /* Er */
	{ NULL, md_pre_raw, md_post_raw, "`", "`" }, /* Ev */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ex */
	{ NULL, md_pre_Fa, md_post_Fa, NULL, NULL }, /* Fa */
	{ NULL, md_pre_Fd, md_post_Fd, "**", "**" }, /* Fd */
	{ NULL, md_pre_raw, md_post_Fl, "**-", "**" }, /* Fl */
	{ NULL, md_pre_Fn, md_post_Fn, NULL, NULL }, /* Fn */
	{ NULL, md_pre_Fd, md_post_raw, "*", "*" }, /* Ft */
	{ NULL, md_pre_raw, md_post_raw, "**", "**" }, /* Ic */
	{ NULL, md_pre_In, md_post_In, NULL, NULL }, /* In */
	{ NULL, md_pre_raw, md_post_raw, "`", "`" }, /* Li */
	{ md_cond_head, md_pre_Nd, NULL, NULL, NULL }, /* Nd */
	{ NULL, md_pre_Nm, md_post_Nm, "**", "**" }, /* Nm */
	{ md_cond_body, md_pre_word, md_post_word, "[", "]" }, /* Op */
	{ NULL, md_pre_abort, NULL, NULL, NULL }, /* Ot */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Pa */
	{ NULL, NULL, NULL, NULL, NULL }, /* Rv */
	{ NULL, NULL, NULL, NULL, NULL }, /* St */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Va */
	{ NULL, md_pre_Vt, md_post_Vt, "*", "*" }, /* Vt */
	{ NULL, md_pre_Xr, NULL, NULL, NULL }, /* Xr */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %A */
	{ NULL, md_pre_raw, md_post_pc, "*", "*" }, /* %B */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %D */
	{ NULL, md_pre_raw, md_post_pc, "*", "*" }, /* %I */
	{ NULL, md_pre_raw, md_post_pc, "*", "*" }, /* %J */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %N */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %O */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %P */
	{ NULL, md_pre__R, md_post_pc, NULL, NULL }, /* %R */
	{ NULL, md_pre__T, md_post__T, NULL, NULL }, /* %T */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %V */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ac */
	{ md_cond_body, md_pre_word, md_post_word, "<", ">" }, /* Ao */
	{ md_cond_body, md_pre_word, md_post_word, "<", ">" }, /* Aq */
	{ NULL, NULL, NULL, NULL, NULL }, /* At */
	{ NULL, NULL, NULL, NULL, NULL }, /* Bc */
	{ NULL, NULL, NULL, NULL, NULL }, /* Bf XXX not implemented */
	{ md_cond_body, md_pre_word, md_post_word, "[", "]" }, /* Bo */
	{ md_cond_body, md_pre_word, md_post_word, "[", "]" }, /* Bq */
	{ NULL, NULL, NULL, NULL, NULL }, /* Bsx */
	{ NULL, NULL, NULL, NULL, NULL }, /* Bx */
	{ NULL, NULL, NULL, NULL, NULL }, /* Db */
	{ NULL, NULL, NULL, NULL, NULL }, /* Dc */
	{ md_cond_body, md_pre_word, md_post_word, "\"", "\"" }, /* Do */
	{ md_cond_body, md_pre_word, md_post_word, "\"", "\"" }, /* Dq */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ec */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ef */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Em */
	{ md_cond_body, md_pre_Eo, md_post_Eo, NULL, NULL }, /* Eo */
	{ NULL, NULL, NULL, NULL, NULL }, /* Fx */
	{ NULL, md_pre_raw, md_post_raw, "**", "**" }, /* Ms */
	{ NULL, md_pre_No, NULL, NULL, NULL }, /* No */
	{ NULL, md_pre_Ns, NULL, NULL, NULL }, /* Ns */
	{ NULL, NULL, NULL, NULL, NULL }, /* Nx */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ox */
	{ NULL, NULL, NULL, NULL, NULL }, /* Pc */
	{ NULL, NULL, md_post_Pf, NULL, NULL }, /* Pf */
	{ md_cond_body, md_pre_word, md_post_word, "(", ")" }, /* Po */
	{ md_cond_body, md_pre_word, md_post_word, "(", ")" }, /* Pq */
	{ NULL, NULL, NULL, NULL, NULL }, /* Qc */
	{ md_cond_body, md_pre_raw, md_post_raw, "'`", "`'" }, /* Ql */
	{ md_cond_body, md_pre_word, md_post_word, "\"", "\"" }, /* Qo */
	{ md_cond_body, md_pre_word, md_post_word, "\"", "\"" }, /* Qq */
	{ NULL, NULL, NULL, NULL, NULL }, /* Re */
	{ md_cond_body, md_pre_Rs, NULL, NULL, NULL }, /* Rs */
	{ NULL, NULL, NULL, NULL, NULL }, /* Sc */
	{ md_cond_body, md_pre_word, md_post_word, "'", "'" }, /* So */
	{ md_cond_body, md_pre_word, md_post_word, "'", "'" }, /* Sq */
	{ NULL, md_pre_Sm, NULL, NULL, NULL }, /* Sm */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Sx */
	{ NULL, md_pre_raw, md_post_raw, "**", "**" }, /* Sy */
	{ NULL, md_pre_raw, md_post_raw, "`", "`" }, /* Tn */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ux */
	{ NULL, NULL, NULL, NULL, NULL }, /* Xc */
	{ NULL, NULL, NULL, NULL, NULL }, /* Xo */
	{ NULL, md_pre_Fo, md_post_Fo, "**", "**" }, /* Fo */
	{ NULL, NULL, NULL, NULL, NULL }, /* Fc */
	{ md_cond_body, md_pre_word, md_post_word, "[", "]" }, /* Oo */
	{ NULL, NULL, NULL, NULL, NULL }, /* Oc */
	{ NULL, md_pre_Bk, md_post_Bk, NULL, NULL }, /* Bk */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ek */
	{ NULL, NULL, NULL, NULL, NULL }, /* Bt */
	{ NULL, NULL, NULL, NULL, NULL }, /* Hf */
	{ NULL, md_pre_raw, md_post_raw, "*", "*" }, /* Fr */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ud */
	{ NULL, NULL, md_post_Lb, NULL, NULL }, /* Lb */
	{ NULL, md_pre_abort, NULL, NULL, NULL }, /* Lp */
	{ NULL, md_pre_Lk, NULL, NULL, NULL }, /* Lk */
	{ NULL, md_pre_Mt, NULL, NULL, NULL }, /* Mt */
	{ md_cond_body, md_pre_word, md_post_word, "{", "}" }, /* Brq */
	{ md_cond_body, md_pre_word, md_post_word, "{", "}" }, /* Bro */
	{ NULL, NULL, NULL, NULL, NULL }, /* Brc */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %C */
	{ NULL, md_pre_skip, NULL, NULL, NULL }, /* Es */
	{ md_cond_body, md_pre_En, md_post_En, NULL, NULL }, /* En */
	{ NULL, NULL, NULL, NULL, NULL }, /* Dx */
	{ NULL, NULL, md_post_pc, NULL, NULL }, /* %Q */
	{ NULL, md_pre_Lk, md_post_pc, NULL, NULL }, /* %U */
	{ NULL, NULL, NULL, NULL, NULL }, /* Ta */
	{ NULL, md_pre_skip, NULL, NULL, NULL }, /* Tg */
};
static const struct md_act *md_act(enum roff_tok);

static const struct md_act *
md_act(enum roff_tok tok)
{
	assert(tok >= MDOC_Dd && tok <= MDOC_MAX);
	return md_acts + (tok - MDOC_Dd);
}

void
markdown_mdoc(void *arg, const struct roff_meta *mdoc)
{
	struct md	md;

	memset(&md, 0, sizeof(struct md));

	md.ascii = arg;

	md.p.outflags = MD_Sm;
	md_word(&md.p, mdoc->title);
	if (mdoc->msec != NULL) {
		md.p.outflags &= ~MD_spc;
		md_word(&md.p, "(");
		md_word(&md.p, mdoc->msec);
		md_word(&md.p, ")");
	}
	md_word(&md.p, "-");
	md_word(&md.p, mdoc->vol);
	if (mdoc->arch != NULL) {
		md_word(&md.p, "(");
		md_word(&md.p, mdoc->arch);
		md_word(&md.p, ")");
	}
	md.p.outflags |= MD_sp;

	md_nodelist(&md, mdoc->first->child);

	md.p.outflags |= MD_sp;
	md_word(&md.p, mdoc->os);
	md_word(&md.p, "-");
	md_word(&md.p, mdoc->date);
	md_word(&md.p, "-");
	md_word(&md.p, mdoc->title);
	if (mdoc->msec != NULL) {
		md.p.outflags &= ~MD_spc;
		md_word(&md.p, "(");
		md_word(&md.p, mdoc->msec);
		md_word(&md.p, ")");
	}
	putchar('\n');

	free(md.p.stack);
}

static void
md_nodelist(struct md *md, struct roff_node *n)
{
	while (n != NULL) {
		md_node(md, n);
		n = n->next;
	}
}

static void
md_node(struct md *md, struct roff_node *n)
{
	const struct md_act	*act;
	int			 cond, process_children, saveflags;

	if (n->type == ROFFT_COMMENT || n->flags & NODE_NOPRT)
		return;

	if (md->p.outflags & MD_nonl)
		md->p.outflags &= ~(MD_nl | MD_sp);
	else if (md->p.outflags & MD_spc &&
	     n->flags & NODE_LINE &&
	     !roff_node_transparent(n))
		md->p.outflags |= MD_nl;

	act = NULL;
	cond = 0;
	process_children = 1;
	n->flags &= ~NODE_ENDED;

	if (n->type == ROFFT_TEXT) {
		if (n->flags & NODE_DELIMC)
			md->p.outflags &= ~(MD_spc | MD_spc_force);
		else if (md->p.outflags & MD_Sm)
			md->p.outflags |= MD_spc_force;
		md_word(&md->p, n->string);
		if (n->flags & NODE_DELIMO)
			md->p.outflags &= ~(MD_spc | MD_spc_force);
		else if (md->p.outflags & MD_Sm)
			md->p.outflags |= MD_spc;
	} else if (n->type == ROFFT_TBL) {
		/*
		 * If this is a table, use code blocks and shunt to the
		 * terminal output.  Use a running ascii object, since
		 * it can (?) change mode in situ. This is because
		 * markdown is not capable of natively rendering the
		 * breadth of tables that tbl(5) can represent.
		 */
		if (n->span->prev == NULL) {
			md->p.outflags |=  MD_sp;
			md_preword(&md->p);
			assert(md->ascii != NULL);
			md->ascii->tcol->rmargin =
			    md->ascii->maxrmargin =
			    md->ascii->defrmargin;
			puts("```");
		}
		term_tbl(md->ascii, n->span);
		if (n->span->next == NULL) {
			term_flushln(md->ascii);
			puts("```");
		}
	} else if (n->type == ROFFT_EQN) {
		/*
		 * If this is an equation, use code blocks and shunt to
		 * the terminal output.  This is because markdown
		 * fundmanetally doesn't support the equation language
		 * without a translator, which is Hard.
		 */
		assert(md->ascii != NULL);
		/* Margins need to be set for eqn(5). */
		md->ascii->tcol->rmargin =
		    md->ascii->maxrmargin =
		    md->ascii->defrmargin;
		md->p.outflags |=  MD_sp;
		md_preword(&md->p);
		puts("```");
		term_eqn(md->ascii, n->eqn);
		term_flushln(md->ascii);
		puts("```");
	} else if (n->tok < ROFF_MAX) {
		switch (n->tok) {
		case ROFF_br:
			process_children = md_pre_br(md, n);
			break;
		case ROFF_sp:
			process_children = md_pre_Pp(md, n);
			break;
		default:
			process_children = 0;
			break;
		}
	} else {
		act = md_act(n->tok);
		cond = act->cond == NULL || (*act->cond)(md, n);
		if (cond && act->pre != NULL &&
		    (n->end == ENDBODY_NOT || n->child != NULL))
			process_children = (*act->pre)(md, n);
	}

	if (process_children && n->child != NULL)
		md_nodelist(md, n->child);

	if (n->flags & NODE_ENDED)
		return;

	if (cond && act->post != NULL)
		(*act->post)(md, n);

	if (n->end != ENDBODY_NOT)
		n->body->flags |= NODE_ENDED;
}

static int
md_cond_head(struct md *md, struct roff_node *n)
{
	return n->type == ROFFT_HEAD;
}

static int
md_cond_body(struct md *md, struct roff_node *n)
{
	return n->type == ROFFT_BODY;
}

static int
md_pre_abort(struct md *md, struct roff_node *n)
{
	abort();
}

static int
md_pre_raw(struct md *md, struct roff_node *n)
{
	const char	*prefix;

	if ((prefix = md_act(n->tok)->prefix) != NULL) {
		md_rawword(&md->p, prefix);
		md->p.outflags &= ~MD_spc;
		if (strchr(prefix, '`') != NULL)
			md->p.code_blocks++;
	}
	return 1;
}

static void
md_post_raw(struct md *md, struct roff_node *n)
{
	const char	*suffix;

	if ((suffix = md_act(n->tok)->suffix) != NULL) {
		md->p.outflags &= ~(MD_spc | MD_nl);
		md_rawword(&md->p, suffix);
		if (strchr(suffix, '`') != NULL)
			md->p.code_blocks--;
	}
}

static int
md_pre_word(struct md *md, struct roff_node *n)
{
	const char	*prefix;

	if ((prefix = md_act(n->tok)->prefix) != NULL) {
		md_word(&md->p, prefix);
		md->p.outflags &= ~MD_spc;
	}
	return 1;
}

static void
md_post_word(struct md *md, struct roff_node *n)
{
	const char	*suffix;

	if ((suffix = md_act(n->tok)->suffix) != NULL) {
		md->p.outflags &= ~(MD_spc | MD_nl);
		md_word(&md->p, suffix);
	}
}

static void
md_post_pc(struct md *md, struct roff_node *n)
{
	struct roff_node *nn;

	md_post_raw(md, n);
	if (n->parent->tok != MDOC_Rs)
		return;

	if ((nn = roff_node_next(n)) != NULL) {
		md_word(&md->p, ",");
		if (nn->tok == n->tok &&
		    (nn = roff_node_prev(n)) != NULL &&
		    nn->tok == n->tok)
			md_word(&md->p, "and");
	} else {
		md_word(&md->p, ".");
		md->p.outflags |= MD_nl;
	}
}

static int
md_pre_skip(struct md *md, struct roff_node *n)
{
	return 0;
}

static void
md_pre_syn(struct md *md, struct roff_node *n)
{
	struct roff_node *np;

	if ((n->flags & NODE_SYNPRETTY) == 0 ||
	    (np = roff_node_prev(n)) == NULL)
		return;

	if (np->tok == n->tok &&
	    n->tok != MDOC_Ft &&
	    n->tok != MDOC_Fo &&
	    n->tok != MDOC_Fn) {
		md->p.outflags |= MD_br;
		return;
	}

	switch (np->tok) {
	case MDOC_Fd:
	case MDOC_Fn:
	case MDOC_Fo:
	case MDOC_In:
	case MDOC_Vt:
		md->p.outflags |= MD_sp;
		break;
	case MDOC_Ft:
		if (n->tok != MDOC_Fn && n->tok != MDOC_Fo) {
			md->p.outflags |= MD_sp;
			break;
		}
		/* FALLTHROUGH */
	default:
		md->p.outflags |= MD_br;
		break;
	}
}

static int
md_pre_An(struct md *md, struct roff_node *n)
{
	switch (n->norm->An.auth) {
	case AUTH_split:
		md->p.outflags &= ~MD_An_nosplit;
		md->p.outflags |= MD_An_split;
		return 0;
	case AUTH_nosplit:
		md->p.outflags &= ~MD_An_split;
		md->p.outflags |= MD_An_nosplit;
		return 0;
	default:
		if (md->p.outflags & MD_An_split)
			md->p.outflags |= MD_br;
		else if (n->sec == SEC_AUTHORS &&
		    ! (md->p.outflags & MD_An_nosplit))
			md->p.outflags |= MD_An_split;
		return 1;
	}
}

static int
md_pre_Ap(struct md *md, struct roff_node *n)
{
	md->p.outflags &= ~MD_spc;
	md_word(&md->p, "'");
	md->p.outflags &= ~MD_spc;
	return 0;
}

static int
md_pre_Bd(struct md *md, struct roff_node *n)
{
	switch (n->norm->Bd.type) {
	case DISP_unfilled:
	case DISP_literal:
		return md_pre_Dl(md, n);
	default:
		return md_pre_D1(md, n);
	}
}

static int
md_pre_Bk(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		return 1;
	case ROFFT_BODY:
		md->p.outflags |= MD_Bk;
		return 1;
	default:
		return 0;
	}
}

static void
md_post_Bk(struct md *md, struct roff_node *n)
{
	if (n->type == ROFFT_BODY)
		md->p.outflags &= ~MD_Bk;
}

static int
md_pre_Bl(struct md *md, struct roff_node *n)
{
	n->norm->Bl.count = 0;
	if (n->norm->Bl.type == LIST_column)
		md_pre_Dl(md, n);
	md->p.outflags |= MD_sp;
	return 1;
}

static void
md_post_Bl(struct md *md, struct roff_node *n)
{
	n->norm->Bl.count = 0;
	if (n->norm->Bl.type == LIST_column)
		md_post_D1(md, n);
	md->p.outflags |= MD_sp;
}

static int
md_pre_D1(struct md *md, struct roff_node *n)
{
	/*
	 * Markdown blockquote syntax does not work inside code blocks.
	 * The best we can do is fall back to another nested code block.
	 */
	if (md->p.code_blocks) {
		md_stack(&md->p, '\t');
		md->p.code_blocks++;
	} else {
		md_stack(&md->p, '>');
		md->p.quote_blocks++;
	}
	md->p.outflags |= MD_sp;
	return 1;
}

static void
md_post_D1(struct md *md, struct roff_node *n)
{
	md_stack(&md->p, (char)-1);
	if (md->p.code_blocks)
		md->p.code_blocks--;
	else
		md->p.quote_blocks--;
	md->p.outflags |= MD_sp;
}

static int
md_pre_Dl(struct md *md, struct roff_node *n)
{
	/*
	 * Markdown code block syntax does not work inside blockquotes.
	 * The best we can do is fall back to another nested blockquote.
	 */
	if (md->p.quote_blocks) {
		md_stack(&md->p, '>');
		md->p.quote_blocks++;
	} else {
		md_stack(&md->p, '\t');
		md->p.code_blocks++;
	}
	md->p.outflags |= MD_sp;
	return 1;
}

static int
md_pre_En(struct md *md, struct roff_node *n)
{
	if (n->norm->Es == NULL ||
	    n->norm->Es->child == NULL)
		return 1;

	md_word(&md->p, n->norm->Es->child->string);
	md->p.outflags &= ~MD_spc;
	return 1;
}

static void
md_post_En(struct md *md, struct roff_node *n)
{
	if (n->norm->Es == NULL ||
	    n->norm->Es->child == NULL ||
	    n->norm->Es->child->next == NULL)
		return;

	md->p.outflags &= ~MD_spc;
	md_word(&md->p, n->norm->Es->child->next->string);
}

static int
md_pre_Eo(struct md *md, struct roff_node *n)
{
	if (n->end == ENDBODY_NOT &&
	    n->parent->head->child == NULL &&
	    n->child != NULL &&
	    n->child->end != ENDBODY_NOT)
		md_preword(&md->p);
	else if (n->end != ENDBODY_NOT ? n->child != NULL :
	    n->parent->head->child != NULL && (n->child != NULL ||
	    (n->parent->tail != NULL && n->parent->tail->child != NULL)))
		md->p.outflags &= ~(MD_spc | MD_nl);
	return 1;
}

static void
md_post_Eo(struct md *md, struct roff_node *n)
{
	if (n->end != ENDBODY_NOT) {
		md->p.outflags |= MD_spc;
		return;
	}

	if (n->child == NULL && n->parent->head->child == NULL)
		return;

	if (n->parent->tail != NULL && n->parent->tail->child != NULL)
		md->p.outflags &= ~MD_spc;
        else
		md->p.outflags |= MD_spc;
}

static int
md_pre_Fa(struct md *md, struct roff_node *n)
{
	int	 am_Fa;

	am_Fa = n->tok == MDOC_Fa;

	if (am_Fa)
		n = n->child;

	while (n != NULL) {
		md_rawword(&md->p, "*");
		md->p.outflags &= ~MD_spc;
		md_node(md, n);
		md->p.outflags &= ~MD_spc;
		md_rawword(&md->p, "*");
		if ((n = n->next) != NULL)
			md_word(&md->p, ",");
	}
	return 0;
}

static void
md_post_Fa(struct md *md, struct roff_node *n)
{
	struct roff_node *nn;

	if ((nn = roff_node_next(n)) != NULL && nn->tok == MDOC_Fa)
		md_word(&md->p, ",");
}

static int
md_pre_Fd(struct md *md, struct roff_node *n)
{
	md_pre_syn(md, n);
	md_pre_raw(md, n);
	return 1;
}

static void
md_post_Fd(struct md *md, struct roff_node *n)
{
	md_post_raw(md, n);
	md->p.outflags |= MD_br;
}

static void
md_post_Fl(struct md *md, struct roff_node *n)
{
	struct roff_node *nn;

	md_post_raw(md, n);
	if (n->child == NULL && (nn = roff_node_next(n)) != NULL &&
	    nn->type != ROFFT_TEXT && (nn->flags & NODE_LINE) == 0)
		md->p.outflags &= ~MD_spc;
}

static int
md_pre_Fn(struct md *md, struct roff_node *n)
{
	md_pre_syn(md, n);

	if ((n = n->child) == NULL)
		return 0;

	md_rawword(&md->p, "**");
	md->p.outflags &= ~MD_spc;
	md_node(md, n);
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, "**");
	md->p.outflags &= ~MD_spc;
	md_word(&md->p, "(");

	if ((n = n->next) != NULL)
		md_pre_Fa(md, n);
	return 0;
}

static void
md_post_Fn(struct md *md, struct roff_node *n)
{
	md_word(&md->p, ")");
	if (n->flags & NODE_SYNPRETTY) {
		md_word(&md->p, ";");
		md->p.outflags |= MD_sp;
	}
}

static int
md_pre_Fo(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		md_pre_syn(md, n);
		break;
	case ROFFT_HEAD:
		if (n->child == NULL)
			return 0;
		md_pre_raw(md, n);
		break;
	case ROFFT_BODY:
		md->p.outflags &= ~(MD_spc | MD_nl);
		md_word(&md->p, "(");
		break;
	default:
		break;
	}
	return 1;
}

static void
md_post_Fo(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_HEAD:
		if (n->child != NULL)
			md_post_raw(md, n);
		break;
	case ROFFT_BODY:
		md_post_Fn(md, n);
		break;
	default:
		break;
	}
}

static int
md_pre_In(struct md *md, struct roff_node *n)
{
	if (n->flags & NODE_SYNPRETTY) {
		md_pre_syn(md, n);
		md_rawword(&md->p, "**");
		md->p.outflags &= ~MD_spc;
		md_word(&md->p, "#include <");
	} else {
		md_word(&md->p, "<");
		md->p.outflags &= ~MD_spc;
		md_rawword(&md->p, "*");
	}
	md->p.outflags &= ~MD_spc;
	return 1;
}

static void
md_post_In(struct md *md, struct roff_node *n)
{
	if (n->flags & NODE_SYNPRETTY) {
		md->p.outflags &= ~MD_spc;
		md_rawword(&md->p, ">**");
		md->p.outflags |= MD_nl;
	} else {
		md->p.outflags &= ~MD_spc;
		md_rawword(&md->p, "*>");
	}
}

static int
md_pre_It(struct md *md, struct roff_node *n)
{
	struct roff_node	*bln;

	switch (n->type) {
	case ROFFT_BLOCK:
		return 1;

	case ROFFT_HEAD:
		bln = n->parent->parent;
		if (bln->norm->Bl.comp == 0 &&
		    bln->norm->Bl.type != LIST_column)
			md->p.outflags |= MD_sp;
		md->p.outflags |= MD_nl;

		switch (bln->norm->Bl.type) {
		case LIST_item:
			md->p.outflags |= MD_br;
			return 0;
		case LIST_inset:
		case LIST_diag:
		case LIST_ohang:
			md->p.outflags |= MD_br;
			return 1;
		case LIST_tag:
		case LIST_hang:
			md->p.outflags |= MD_sp;
			return 1;
		case LIST_bullet:
			md_rawword(&md->p, "*\t");
			break;
		case LIST_dash:
		case LIST_hyphen:
			md_rawword(&md->p, "-\t");
			break;
		case LIST_enum:
			md_preword(&md->p);
			if (bln->norm->Bl.count < 99)
				bln->norm->Bl.count++;
			printf("%d.\t", bln->norm->Bl.count);
			md->p.escflags &= ~ESC_FON;
			break;
		case LIST_column:
			md->p.outflags |= MD_br;
			return 0;
		default:
			return 0;
		}
		md->p.outflags &= ~MD_spc;
		md->p.outflags |= MD_nonl;
		md->p.outcount = 0;
		md_stack(&md->p, '\t');
		if (md->p.code_blocks || md->p.quote_blocks)
			md->p.list_blocks++;
		return 0;

	case ROFFT_BODY:
		bln = n->parent->parent;
		switch (bln->norm->Bl.type) {
		case LIST_ohang:
			md->p.outflags |= MD_br;
			break;
		case LIST_tag:
		case LIST_hang:
			md_pre_D1(md, n);
			break;
		default:
			break;
		}
		return 1;

	default:
		return 0;
	}
}

static void
md_post_It(struct md *md, struct roff_node *n)
{
	struct roff_node	*bln;
	int			 i, nc;

	if (n->type != ROFFT_BODY)
		return;

	bln = n->parent->parent;
	switch (bln->norm->Bl.type) {
	case LIST_bullet:
	case LIST_dash:
	case LIST_hyphen:
	case LIST_enum:
		md_stack(&md->p, (char)-1);
		if (md->p.code_blocks || md->p.quote_blocks)
			md->p.list_blocks--;
		break;
	case LIST_tag:
	case LIST_hang:
		md_post_D1(md, n);
		break;

	case LIST_column:
		if (n->next == NULL)
			break;

		/* Calculate the array index of the current column. */

		i = 0;
		while ((n = n->prev) != NULL && n->type != ROFFT_HEAD)
			i++;

		/*
		 * If a width was specified for this column,
		 * subtract what printed, and
		 * add the same spacing as in mdoc_term.c.
		 */

		nc = bln->norm->Bl.ncols;
		i = i < nc ? strlen(bln->norm->Bl.cols[i]) - md->p.outcount +
		    (nc < 5 ? 4 : nc == 5 ? 3 : 1) : 1;
		if (i < 1)
			i = 1;
		while (i-- > 0)
			putchar(' ');

		md->p.outflags &= ~MD_spc;
		md->p.escflags &= ~ESC_FON;
		md->p.outcount = 0;
		break;

	default:
		break;
	}
}

static void
md_post_Lb(struct md *md, struct roff_node *n)
{
	if (n->sec == SEC_LIBRARY)
		md->p.outflags |= MD_br;
}

static int
md_pre_Lk(struct md *md, struct roff_node *n)
{
	const struct roff_node *link, *descr, *punct;

	if ((link = n->child) == NULL)
		return 0;

	/* Find beginning of trailing punctuation. */
	punct = n->last;
	while (punct != link && punct->flags & NODE_DELIMC)
		punct = punct->prev;
	punct = punct->next;

	/* Link text. */
	descr = link->next;
	if (descr == punct)
		descr = link;  /* no text */
	md_rawword(&md->p, "[");
	md->p.outflags &= ~MD_spc;
	do {
		md_word(&md->p, descr->string);
		descr = descr->next;
	} while (descr != punct);
	md->p.outflags &= ~MD_spc;

	/* Link target. */
	md_rawword(&md->p, "](");
	md_uri(&md->p, link->string);
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, ")");

	/* Trailing punctuation. */
	while (punct != NULL) {
		md_word(&md->p, punct->string);
		punct = punct->next;
	}
	return 0;
}

static int
md_pre_Mt(struct md *md, struct roff_node *n)
{
	const struct roff_node *nch;

	md_rawword(&md->p, "[");
	md->p.outflags &= ~MD_spc;
	for (nch = n->child; nch != NULL; nch = nch->next)
		md_word(&md->p, nch->string);
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, "](mailto:");
	for (nch = n->child; nch != NULL; nch = nch->next) {
		md_uri(&md->p, nch->string);
		if (nch->next != NULL) {
			putchar(' ');
			md->p.outcount++;
		}
	}
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, ")");
	return 0;
}

static int
md_pre_Nd(struct md *md, struct roff_node *n)
{
	md->p.outflags &= ~MD_nl;
	md->p.outflags |= MD_spc;
	md_word(&md->p, "-");
	return 1;
}

static int
md_pre_Nm(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		md->p.outflags |= MD_Bk;
		md_pre_syn(md, n);
		break;
	case ROFFT_HEAD:
	case ROFFT_ELEM:
		md_pre_raw(md, n);
		break;
	default:
		break;
	}
	return 1;
}

static void
md_post_Nm(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		md->p.outflags &= ~MD_Bk;
		break;
	case ROFFT_HEAD:
	case ROFFT_ELEM:
		md_post_raw(md, n);
		break;
	default:
		break;
	}
}

static int
md_pre_No(struct md *md, struct roff_node *n)
{
	md->p.outflags |= MD_spc_force;
	return 1;
}

static int
md_pre_Ns(struct md *md, struct roff_node *n)
{
	md->p.outflags &= ~MD_spc;
	return 0;
}

static void
md_post_Pf(struct md *md, struct roff_node *n)
{
	if (n->next != NULL && (n->next->flags & NODE_LINE) == 0)
		md->p.outflags &= ~MD_spc;
}

static int
md_pre_Pp(struct md *md, struct roff_node *n)
{
	md->p.outflags |= MD_sp;
	return 0;
}

static int
md_pre_Rs(struct md *md, struct roff_node *n)
{
	if (n->sec == SEC_SEE_ALSO)
		md->p.outflags |= MD_sp;
	return 1;
}

static int
md_pre_Sh(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		if (n->sec == SEC_AUTHORS)
			md->p.outflags &= ~(MD_An_split | MD_An_nosplit);
		break;
	case ROFFT_HEAD:
		md->p.outflags |= MD_sp;
		md_rawword(&md->p, n->tok == MDOC_Sh ? "#" : "##");
		break;
	case ROFFT_BODY:
		md->p.outflags |= MD_sp;
		break;
	default:
		break;
	}
	return 1;
}

static int
md_pre_Sm(struct md *md, struct roff_node *n)
{
	if (n->child == NULL)
		md->p.outflags ^= MD_Sm;
	else if (strcmp("on", n->child->string) == 0)
		md->p.outflags |= MD_Sm;
	else
		md->p.outflags &= ~MD_Sm;

	if (md->p.outflags & MD_Sm)
		md->p.outflags |= MD_spc;

	return 0;
}

static int
md_pre_Vt(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BLOCK:
		md_pre_syn(md, n);
		return 1;
	case ROFFT_BODY:
	case ROFFT_ELEM:
		md_pre_raw(md, n);
		return 1;
	default:
		return 0;
	}
}

static void
md_post_Vt(struct md *md, struct roff_node *n)
{
	switch (n->type) {
	case ROFFT_BODY:
	case ROFFT_ELEM:
		md_post_raw(md, n);
		break;
	default:
		break;
	}
}

static int
md_pre_Xr(struct md *md, struct roff_node *n)
{
	n = n->child;
	if (n == NULL)
		return 0;
	md_node(md, n);
	n = n->next;
	if (n == NULL)
		return 0;
	md->p.outflags &= ~MD_spc;
	md_word(&md->p, "(");
	md_node(md, n);
	md_word(&md->p, ")");
	return 0;
}

static int
md_pre__R(struct md *md, struct roff_node *n)
{
	const char		*arg, *cp;

	arg = n->child->string;

	if (strncmp(arg, "RFC ", 4) != 0)
		return 1;
	cp = arg += 4;
	while (isdigit((unsigned char)*cp))
		cp++;
	if (*cp != '\0')
		return 1;

	md_rawword(&md->p, "[RFC ");
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, arg);
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, "](http://www.rfc-editor.org/rfc/rfc");
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, arg);
	md->p.outflags &= ~MD_spc;
	md_rawword(&md->p, ".html)");
	return 0;
}

static int
md_pre__T(struct md *md, struct roff_node *n)
{
	if (n->parent->tok == MDOC_Rs && n->parent->norm->Rs.quote_T)
		md_word(&md->p, "\"");
	else
		md_rawword(&md->p, "*");
	md->p.outflags &= ~MD_spc;
	return 1;
}

static void
md_post__T(struct md *md, struct roff_node *n)
{
	md->p.outflags &= ~MD_spc;
	if (n->parent->tok == MDOC_Rs && n->parent->norm->Rs.quote_T)
		md_word(&md->p, "\"");
	else
		md_rawword(&md->p, "*");
	md_post_pc(md, n);
}

static int
md_pre_br(struct md *md, struct roff_node *n)
{
	md->p.outflags |= MD_br;
	return 0;
}
