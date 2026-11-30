# Undeclared package @name/%name (no my/our): one global across subs,
# packages, local, glob alias, refs. A user `sub fill` is not Text::Wrap.
sub fill { $g[$_[0]] = $_[0] * 2; $gh{"k$_[0]"} = $_[0]; }
fill($_) for 0..3;
print "g=[@g] n=", scalar(@g), " last=$#g\n";
print "main=[@main::g] mh=", join(",", map { "$_=$main::gh{$_}" } sort keys %gh), "\n";
$main::q[0] = "viaqual"; print "q=$q[0]\n";
{ local @g = (9); print "local=[@g]\n"; } print "after=[@g]\n";
package Foo; $pa[0] = "foo0"; sub show { print "foo=[@pa]\n" }
package main; Foo::show(); print "mainpa=[@pa] foopa=[@Foo::pa]\n";
my @x = (1); $x[1] = 2; print "lex=[@x]\n";
@s = sort { $b <=> $a } (3,1,2); print "s=[@s]\n";
%h2 = (a=>1, b=>2); $h2{c} = 3; print join(",", map {"$_$h2{$_}"} sort keys %h2), "\n";
print exists $h2{a} ? "e" : "ne", " ", delete $h2{a}, " ", scalar(keys %h2), "\n";
$r = \@g; push @$r, 99; print "ref=[@g]\n";
for my $e (@g) { $e++ } print "alias=[@g]\n";
sub peek { print "peek=[@g] h=", join(",", sort keys %gh), "\n" }
{ local @g = (5,6); local %gh = (z=>1); peek(); print "inq=[@main::g]\n"; }
peek();
*al = \@g; $al[0] = "A"; print "glob=[@g]\n";
print "deep_done\n";
