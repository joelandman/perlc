# D215 (1a): a trailing `return` in a `do { BLOCK }` at the top level of the
# program is a *real* sub-return, not a value that the do-block can capture.
# With no enclosing subroutine to return from, Perl dies with
# "Can't return outside a subroutine" (exit 255). The do-block's value is
# never produced — nothing after the return executes.
#
# Before the fix, perlc treated the trailing return as a captured block value
# (or crashed emitting a mid-IR terminator), so the program either ran on or
# failed to compile instead of dying.

do {
    return 5;
};

print "REACHED_AFTER_RETURN\n";
