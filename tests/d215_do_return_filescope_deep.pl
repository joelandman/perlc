# D215 (1a + 1c): the value of a `do { BLOCK }` and what a trailing `return`
# in a do-block does at the top level of a program.
#
# 1c — A trailing print / say / printf in a do-block contributes its own
#      return value (1 on success) as the block's value, just like the last
#      expression would.
#
# 1a — A trailing `return` in a do-block at the TOP LEVEL of the program is a
#      *real* sub-return: with no enclosing subroutine to return from, Perl
#      dies with "Can't return outside a subroutine" (exit 255). The do-block's
#      value is never produced and nothing after the return executes. (Inside a
#      subroutine the same form returns from that sub; inside `eval { }` it
#      returns from the eval block. Neither of those is exercised here.)

use v5.10;
# The terminal `do { return 99 }` below dies at top level. The do-block value
# assertions above it all print before the die: under the harness the streams
# are piped, so perl and perlc buffer stdout identically and emit the die
# message before the flushed stdout — both produce the same ordering.

# --- do-block VALUE semantics (these do NOT die) ---

# scalar context: the last statement's value
my $s1 = do { 1 + 2 + 39 };
print "scalar=[$s1]\n";                 # 42

# list context: the whole list (D215 list-context fix)
my @l1 = do { 1, 2, 3 };
print "list=@l1\n";                     # 1 2 3

# last value wins across multiple statements
my $s2 = do { my $x = 5; $x * 4; $x - 1 };
print "lastwins=[$s2]\n";               # 4

# embedded in a larger expression
my $z = 10 + do { 32 };
print "embedded=[$z]\n";                # 42

# 1c — trailing print / say / printf contribute their return value 1
my $p = do { print "abc" };
my $y = do { say "def" };
my $q = do { printf "%d", 7 };
print "ret1=[$p][$y][$q]\n";            # ret1=[1][1][1]

# --- 1a — a trailing 'return' in a top-level do-block is a sub-return ---
# --- with no enclosing sub, so it DIES. Nothing after it runs. ---
my $bad = do { return 99 };
print "REACHED_BAD=[$bad]\n";
