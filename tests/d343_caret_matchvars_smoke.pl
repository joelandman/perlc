# D343: ${^PREMATCH} / ${^MATCH} / ${^POSTMATCH} — the /p match-control
# variables, in BOTH the code form and the string-interpolation form.
# Real perl leaves them UNDEF unless the pattern carried /p (it warns
# otherwise), so every match here uses /p (and /g in the loop) to stay
# byte-identical; $& always works and is checked alongside. (The bare $`
# / $' forms are a separate, pre-existing perlc lexer gap — not exercised.)
use strict; use warnings;

my $s = "alphaXXbetaXXgamma";

# code form, single match with /p
if ($s =~ /XX/p) {
    print "1 pre=[${^PREMATCH}]\n";
    print "2 match=[${^MATCH}]\n";
    print "3 post=[${^POSTMATCH}]\n";
}

# $& is always available (no /p needed)
if ($s =~ /XX/) {
    print "4 dollar-and=[$&]\n";
}

# string-interpolation form
if ($s =~ /beta/p) {
    print "5 interp-pre=[${^PREMATCH}]\n";
    print "6 interp-post=[${^POSTMATCH}]\n";
    print "7 interp-in-str=[pre=${^PREMATCH}|post=${^POSTMATCH}]\n";
}

# $+ (last bracket match) alongside
if ($s =~ /(alp)ha/p) {
    print "8 plus=[$+] pre=[${^PREMATCH}] post=[${^POSTMATCH}]\n";
}