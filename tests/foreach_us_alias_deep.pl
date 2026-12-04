# D299f: the global $_ alias in foreach / map / grep: exits (last, next,
# return, die), nesting, a sub with its own loop, local $_, $_ restored
# after the loop, a sub's readline clobbering the element (perl's own
# behavior), while-modifier readline, and definedness in while conditions.
use strict;
use warnings;
our @log;
sub note { push @log, defined $_ ? $_ : "undef" }
sub up { $_ = uc $_ }
sub add { $_ .= shift }

$_ = "outer";
for (qw(a b c)) { note() }
note();
print "1: @log\n"; @log = ();

my @a = qw(x y z);
up() for @a;
add("!") foreach @a;
print "2: @a\n";

for (1 .. 5) { next if $_ == 2; last if $_ == 4; note() }
note();
print "3: @log\n"; @log = ();

sub first_big { for (@_) { return $_ if big() } return "none" }
sub big { $_ > 10 }
print "4: ", first_big(3, 12, 40), " ", first_big(1, 2), "\n";
note();
print "5: @log\n"; @log = ();

my @r;
for my $round (1 .. 3) {
    my $ok = eval {
        for (qw(p q r)) { note(); die "stop at $_\n" if $_ eq "q" && $round == 2 }
        1;
    };
    push @r, $ok ? "ok" : "died";
}
note();
print "6: @r | @log\n"; @log = ();

sub inner_loop { my @x; for (qw(i j)) { push @x, tag() } return join(",", @x) }
sub tag { "<$_>" }
my @nest;
for (qw(o1 o2)) { push @nest, tag() . inner_loop() . tag() }
print "7: @nest\n";

sub with_local { local $_ = "L"; note(); }
for (qw(m n)) { with_local(); note() }
print "8: @log\n"; @log = ();

my @mm = map { tag() } qw(k1 k2);
my @gg = grep { big() } 5, 50, 500;
my @nested = map { my $o = $_; join "", map { tag() } $o, "$o!" } qw(u v);
print "9: @mm | @gg | @nested\n";

my %h = (a => 1);
sub hv { $h{$_} // "-" }
print "10: ", join(",", map { hv() } qw(a b)), "\n";

my $file = $0;
sub count_lines { open my $fh, "<", $file or die; my $c = 0; $c++ while <$fh>; $c }
my @files = ($file);
my $cnt = 0;
for (@files) { $cnt = count_lines() }
print "11: ", ($cnt > 20 ? "counted" : "count=$cnt"), " ", (defined $files[0] ? "kept" : "clobbered"), "\n";

my $tmp = "/tmp/perlc_us_alias_$$.txt";
open my $out, ">", $tmp or die; print $out "first\n0"; close $out;
open my $in, "<", $tmp or die; my @seen; push @seen, $_ while <$in>; close $in;
open $in, "<", $tmp or die; my $k = 0; while (my $l = <$in>) { $k++ } close $in;
open $in, "<", $tmp or die; my $j = 0; my $line; while ($line = <$in>) { $j++ } close $in;
unlink $tmp;
chomp @seen;
print "12: @seen k=$k j=$j\n";
print "13: $_\n";
# builtins with an implicit $_ inside a called sub
my @x = (" Ab c\n", "xYz\n");
my @rr;
sub g1 { s/^\s+//; }
sub g2 { tr/a-z/A-Z/; }
sub g3 { push @rr, /([A-Z])/ ? $1 : "-"; }
sub g4 { chomp; }
sub g5 { push @rr, lc, uc, length, ucfirst, lcfirst; }
sub g6 { push @rr, join("|", split); }
sub g7 { push @rr, ord, quotemeta; }
sub g8 { print; print "\n"; }
sub g9 { push @rr, defined ? "d" : "u"; }
for (@x) { g8() }
g1() for @x; g4() for @x; g2() for @x;
g3() for @x; g5() for @x; g6() for @x; g7() for @x; g9() for @x;
print "14: ", join(",", @x), " | ", join(",", @rr), "\n";
