# D369 deep: comma expressions in control-flow conditions — while, if, elsif,
# unless, until, do-while (paren + no-paren), side-effect preservation (the
# LWP/Protocol.pm `while ($content = &$collector, length $$content)` shape), and
# regressions (plain conditions, `while ()`, plain do-while). A comma expression
# is an ArrayLit in perlc: boolean context yields the LAST element with all
# elements evaluated, so the side effects in earlier elements run.
# while — the assign side effect runs each iteration
my $i = 0;
while ($i = $i + 1, $i < 3) { }
print "while-i=$i\n";                       # 3
# if / elsif / unless
my $x;
if      ($x = 0, $x)     { print "if-a\n"; }
elsif   ($x = 1, $x)     { print "elsif-b\n"; }
else                     { print "else-c\n"; }
unless  ($x = 1, $x > 5) { print "unless-notbig\n"; }
# until
my $j = 0;
until ($j = $j + 1, $j >= 3) { }
print "until-j=$j\n";                       # 3
# do-while — parenthesized and unparenthesized (D166) conditions
my $k = 0;
do { $k++; } while ($k, $k < 3);
print "dowhile-paren=$k\n";                 # 3
my $m = 0;
do { $m++; } while 1, $m < 3;
print "dowhile-noparen=$m\n";               # 3
# the LWP/Protocol.pm shape: assignment side effect + length in the condition
my $content; my $data = "hi"; my $collector = sub { return \$data; };
my $n = 0;
while ($content = &$collector, length $$content) { $n++; last if $n > 2; }
print "lwp-n=$n\n";                         # 3
# regressions — plain conditions and the empty-while / do-while forms
my $p = 0; while ($p < 3) { $p++; }              print "plain-while=$p\n";
my $q = 0; while () { $q++; last if $q > 2; }    print "empty-while=$q\n";
my $r = 0; do { $r++; } while $r < 3;            print "plain-dowhile=$r\n";