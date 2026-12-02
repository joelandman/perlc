# Global destruction (D290): lexical scalars, arrays and hashes of the main
# program, an object held by a closure (freed with the closure), a lexical
# a named sub uses (kept until global destruction), an END block (after the
# lexicals, before global destruction), and exit() from inside a sub. Only
# one object reaches global destruction: perl visits those in memory order.
use strict;
use warnings;
package Obj;
sub new { my ($c, $n) = @_; bless { n => $n }, $c }
sub DESTROY { my $s = shift; print "DESTROY $s->{n}\n" }
package Arr;
sub new { my ($c, $n) = @_; bless [$n], $c }
sub DESTROY { print "DESTROY arr $_[0][0]\n" }
package NoDestroy;
sub new { bless {}, shift }
package main;
END { print "END block\n" }
my $lex = Obj->new("lex-scalar");
my @list = (Obj->new("lex-array-0"), Obj->new("lex-array-1"));
my %map = (k => Obj->new("lex-hash"));
my $arr = Arr->new("lex-arrayobj");
my $plain = NoDestroy->new;
my $kept = Obj->new("kept-by-sub");
sub peek { $kept->{n} }
my $counter = do { my $held = Obj->new("closure"); sub { $held->{n} } };
for my $i (1 .. 3) { my $tmp = Obj->new("loop-$i"); }
my $replaced = Obj->new("replaced-old");
$replaced = Obj->new("replaced-new");
sub finish { my $f = shift; print "finishing ", $f->(), " ", peek(), "\n"; exit 0 }
finish($counter);
print "not reached\n";
