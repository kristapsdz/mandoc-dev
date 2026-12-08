# Rendering

- For reasons unknown, the isascii(3) et al. manpages always renders
  funny around the word isspace(3).

# General

- Pager shouldn't build/run at all without wchar\_t.
- dbdir autogenerate should be synchronous.
- Environment variables for dbdir, manoutput, etc.
- Passthrough manpages (catman) should convert to ANSI.

# Apropos

- OSC8 clickables should somehow have full path in them?

# Paging

- See the FIXMEs in the code.
- Searching
   - Search history.
     - Up arrow in search should go to last substring match?
     - Down arrow too...
     - Tab-complete previous searches (show greyed out full possible text)
   - Current line jumped-to somehow rendered differently?
     - On the last page, "n" doesn't do anything, but in less(1) it
       scrolls after the end of the page to show the current search
       result at the top.  Can we do better?
     - Maybe change the background slightly, or have a margin caret?
- Header/footer variables
   - Generally smarter algorithm for display precedence
   - Allow colour escapes around header/footer variables
   - Controlling header/footer display with width conditionals?
- Reaching into manpages themselves for header/footer:
   - Current section/subsection
   - Current manpage, even
- Keybindings for...
   - Jumping paragraphs
   - Jumping sections
- :commands for searching new manpages, export, etc.
- For wide terminals, have option of side-header-ish?
- Intercept SIGTSTP/SIGCONT to save and restore screen
- Width should respond to man.conf(5) width?
   - Or separate manpager width?
