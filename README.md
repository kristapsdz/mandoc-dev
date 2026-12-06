# Introduction

This is a research and development repository of upstream
[mandoc](https://mandoc.bsd.lv).  It is not official and it is not a
promise of future work in mandoc.  If you want to push the envelope,
this is the place for you.

**Do not bundle this with a distribution.**

**Do not assume this is will appear in a future version of mandoc.**

**Do not ask for features or give drive-by commentary.**

**Write code, don't generate it.**

The repository tracks with upstream mandoc in the `upstream` branch,
which can be synchronised by running (you must have an account on the
CVS server where mandoc lives):

```
git checkout upstream
git cvsimport -v -o upstream -d :ext:user@host:/home/cvs/mandoc mandoc
git push # --force-with-lease?
```

**Do not push to the upstream branch unless it's coming directly from
the mandoc repository.  Do not make local changes.**

Then, rebase the development changes:

```
git checkout devel
git rebase upstream
git push --force-with-lease
```

# Building and testing

This hasn't changed from the upstream branch.

```
./configure
make
make regress
doas make install # or sudo
```

Copy `configure.local.example` into `configure.local` to override
build-time defaults, then reconfigure and rebuild.

# Development

All the usual rules: regress must pass, documentation, etc.

If adding files or changing dependencies, run `make depend` to update
the dependency file `Makefile.depend`.

# Changes

There are significant changes between the development branch and
upstream.  Some brief notes:

- ANSI escapes

  Traditionally, mandoc uses "backspace" escapes to effect styling,
  which allows for bold and underling by essentially outputting a
  character or underline, the backspace character `\b`, then the
  character to style.  This was how printers in ancient times showed
  those styles.  The pager for man (`less` or `more`, or whatever) is
  then responsible for converting the encoding into ANSI, which can
  display on virtual terminals.

  In this branch, mandoc can output ANSI escapes directly.  See
  `configure.local.example` for build-time enabling.  It's then the
  default.  See man.conf(5) and mandoc(1) for turning on and off.

- PS/PDF improvements

  Improve the layout of PS/PDF, and allow for additional fonts specified
  in manpages (bold, italic, underline, fixed, etc.).

- Colours (see "ANSI escapes")

  If ANSI escapes are enabled, colours in the terminal may also be
  enabled.  See man.conf(5) and mandoc(1) for turning on and off. 

- Links (see "ANSI escapes")

  Links may be enabled in the terminal with man.conf(5) and mandoc(1)
  options.  These are supported for regular HTTP/HTTPS and manpages with
  the `x-man-page` schema.  You'll need a conformant terminal: OpenBSD's
  default xterm does not support links.  Look for "OSC8".  `kitty` is an
  example.

  If you want to play with `x-man-page` links in (e.g.) kitty, it helps
  to have `xdg` respond to these links.  This is an absolute PITA: the
  `xdg` system is utterly bananas. For example, you can have a
  desktop override for opening manpages with the shell.[^1]

- De-localised *mandoc.db* database directory

  Traditionally, mandoc would put *mandoc.db* databases in manpath roots
  (like */usr/share/man*), which would be updated by root running
  `makewhatis` when new manpages were introduced.  However, regular
  users cannot update these unless in directories they control.  This
  creates an administrative burden in keeping `mandoc.db` entries up to
  date.  Moreover, on some systems (like Apple), even root cannot change
  the contents of protected directories.

  De-localised *mandoc.db*, documented in man.conf(5) with build-time
  defaults described in `configure.local.example`, allows for putting
  all of the databases in one place, usually in a user's control.

- Dynamic manpaths

  Instead of needing to manually build up a manpath from `$PATH`
  components, which can change easily, allow the manpath to
  automatically adjust itself to the `$PATH` variable.  This is
  documented in man.conf(5).

  This sits nicely alongside de-localised *mandoc.db*.

- Manpage provenance

  When you run `man ls`, where is the manpage coming from?  Maybe it's
  the `ls` you wanted, maybe it's not?  There's no way of knowing.
  mandoc can now output where a manpage was sourced (its manpath): see
  man.conf(5) and mandoc(1) for details.

  It does the same thing for apropos(1) and whatis(1) output.  On that
  note...

- Apropos apropos

  Instead of dumping the output of apropos to the terminal, show it
  decorated with ANSI escapes (if built).  This also responds to whether
  the manpath should be shown by grouping manpages in manpath sections.

  Apropos also now responds to the media type request (**-T**), so now
  all mandoc components can, for example, backend a web view driving a
  GUI application.

- Internal paging

  Instead of relying on `less` or `more`, have an internal pager that
  has manpage-specific features, for example, automatically re-flowing
  manpage content on window-resize.

  See mandoc-pager(7) for details.

[^1]: For example, in *~/.local/share/applications/man.desktop*:
    
    ```
    [Desktop Entry]
    Name=man
    Comment=comment
    GenericName=Manpage Viewer
    Exec=/usr/local/bin/kitty /bin/ksh -l /home/kristaps/.local/bin/man.sh
    Terminal=false
    Type=Application
    MimeType=x-scheme-handler/x-man-page;
    ```
    
    This will trigger the following script:
    
    ```
    #! /bin/sh
    
    echo $@ | \
      sed -E -e 's!x-man-page://!!' -e 's/(.*)\/(.*)/\1 \2/' | \
      xargs man
    ```
    
    I don't remember off-hand how to have `xdg` remember the new desktop
    file.  I think it's `update-desktop-database`.
