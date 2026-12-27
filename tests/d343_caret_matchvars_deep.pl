# D343 deep: the /g loop progression — each iteration's PREMATCH/POSTMATCH
# tracks the current match position (verified identical to real perl 5.44
# on "aXXbXXc": four iterations), the variables reset per new match, and
# the interpolation form inside a loop body.
use strict; use warnings;

my $s2 = "aXXbXXc";
my $n = 0;
while ($s2 =~ /X/gp) {
    $n++;
    print "iter$n pre=[${^PREMATCH}] post=[${^POSTMATCH}]\n";
}
print "total=$n\n";

# a new match resets the variables
if ("zzz" =~ /z/p) {
    print "reset-pre=[${^PREMATCH}] reset-post=[${^POSTMATCH}]\n";
}

# POSTMATCH of the last /g iteration is the tail after the final match.
# Captured inside the loop via the caret vars (the bare $` / $' forms are
# a separate, pre-existing perlc lexer gap).
my $s3 = "one-two-three";
my @parts;
my $lastpost;
while ($s3 =~ /-/gp) {
    push @parts, ${^PREMATCH};
    $lastpost = ${^POSTMATCH};
}
push @parts, $lastpost;
print "loop-tail=[", join("|", @parts), "]\n";

# interpolation form in a loop (subject is a VARIABLE: perlc's /g does not
# advance pos over a literal string — a separate pre-existing bug)
my $s4 = "a1b2c3";
my $i = 0;
my @seen;
while ($s4 =~ /(\d)/gp) {
    $i++;
    push @seen, "${^PREMATCH}>${^MATCH}<${^POSTMATCH}";
}
print "interp-loop-1=[$seen[0]]\n";
print "interp-loop-2=[$seen[1]]\n";
print "interp-loop-3=[$seen[2]]\n";
print "interp-total=$i\n";