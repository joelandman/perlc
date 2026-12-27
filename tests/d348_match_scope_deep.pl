# D348 deep: match-state save/restore across sub / eval / die boundaries.
# See d348_match_scope_smoke.pl for the full rationale.  These cases exercise
# deeper call chains, mutual recursion, eval blocks, and die unwinding.  They
# stay within the behavior the fix guarantees: distinct-sub chains, mutual
# recursion whose base case does not match, and the safe recursion pattern
# (save $1 to a lexical before recursing).  Reading %+{name} is a separate
# pre-existing perlc gap, so %+ is not exercised here.
use strict;
use warnings;

# 1. 3-level distinct-sub chain: each level's match is confined to it
sub d0 { return "leaf" }
sub d1 { my $s="q1"; $s=~/(q1)/; my $r=d0(); return $r."|a[$1]" }
sub d2 { my $s="q2"; $s=~/(q2)/; my $r=d1(); return $r."|a[$1]" }
my $sd="abc"; $sd=~/(b)/;
my $rd=d2();
print "1 ret=[$rd] top[$1]\n";

# 2. mutual recursion (two distinct subs); the base case returns without
#    matching, so every level's read is its own
sub m_even { my $n=shift; return "e" if $n<=0; my $s="e$n"; $s=~/(e$n)/; my $r=m_odd($n-1); return $r."|ae[$1]" }
sub m_odd  { my $n=shift; return "o" if $n<=0; my $s="o$n"; $s=~/(o$n)/; my $r=m_even($n-1); return $r."|ao[$1]" }
my $sm="abc"; $sm=~/(b)/;
my $rm=m_even(2);
print "2 ret=[$rm] top[$1]\n";

# 3. eval block: the block's match does not leak out
my $s3="abcdef"; $s3=~/(c)/;
eval { my $t="xyz"; $t=~/(y)/ };
print "3 after_eval=[$1]\n";

# 4. caught die: a sub that matched then died — the caller's captures are
#    restored to the pre-eval state (perl_die unwinds the snapshot stack)
sub dies_after { my $t="xyz"; $t=~/(y)/; die "boom\n" }
my $s4="abc"; $s4=~/(b)/;
eval { dies_after() };
print "4 after_die=[$1]\n";

# 5. nested eval: the inner die is caught by the inner eval
my $s5="qqq"; $s5=~/(q)/;
eval {
  eval { my $t="zzz"; $t=~/(z)/; die "inner\n" };
  print "5 inner_caught=[$1]\n";
};
print "5 after=[$1]\n";

# 6. a die in a deeper chain, caught at the top
sub lvl_a { my $t="a1"; $t=~/(a1)/; die "deep\n" }
sub lvl_b { lvl_a() }
my $s6="mmm"; $s6=~/(m)/;
eval { lvl_b() };
print "6 after=[$1]\n";

# 7. $& is restored across a caught die
my $s7="fff"; $s7=~/(f)/;
eval { dies_after() };
my $amp = $&;
print "7 amp=[$amp]\n";

# 8. pre/postmatch are saved/restored across a sub call.  Read via
#    ${^PREMATCH}/${^POSTMATCH} with /p: the bare $` / $' forms are a
#    separate pre-existing perlc lexer gap (D343's tests avoid them too),
#    and in-string interpolation is another separate gap.
sub pm { my $t="xyz"; $t=~/(y)/p; }
my $s8="abcdef"; $s8=~/c/p;
my $pre1 = ${^PREMATCH}; my $post1 = ${^POSTMATCH};
pm();
my $pre2 = ${^PREMATCH}; my $post2 = ${^POSTMATCH};
print "8 pre=[$pre1][$pre2] post=[$post1][$post2]\n";

# 9. the safe recursion pattern: save $1 to a lexical before recursing
sub recS { my $n=shift; return "leaf" if $n<=0; my $s="q$n"; $s=~/(q$n)/; my $own=$1; my $r=recS($n-1); return "own=$own after=$1" }
my $s9="abc"; $s9=~/(b)/;
print "9 ret=[", recS(1), "] top[$1]\n";

# 10. multiple capture groups across a call
sub two { my $t="hello"; $t=~/(h)(e)/; return "two[$1$2]" }
my $s10="world"; $s10=~/(w)(o)/;
my $r10=two();
print "10 ret=[$r10] a=[$1] b=[$2]\n";