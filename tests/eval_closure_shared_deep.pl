# Eval-only names next to a capturing closure (D298): a sub returning both
# closures, a loop creating pairs (each iteration's variable), last out of
# the loop, an object kept alive by the capturing closure only (DESTROY
# when that closure goes), many short-lived pairs in a loop, and an eval
# result passed straight to a sub (it used to keep its object alive).
use strict;
use warnings;
no warnings 'closure';
package Obj;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
sub show { defined $_[0] ? (ref $_[0] ? $_[0]{n} : $_[0]) : "undef" }

sub pair { my $v = shift; return (sub { $v }, sub { show(eval '$v') }) }
my ($s, $w) = pair("returned");
print "sub pair: ", $s->(), " / ", $w->(), "\n";

my @keep;
for my $i (1 .. 3) {
    my $z = "z$i";
    push @keep, [sub { $z }, sub { show(eval '$z') }];
    last if $i == 2;
}
print "loop: ", join(" ", map { $_->[0]->() . "/" . $_->[1]->() } @keep), "\n";

my ($holder, $viewer);
{
    my $o = Obj->new("held");
    $holder = sub { $o };
    $viewer = sub { show(eval '$o') };
    print "viewer inside: ", $viewer->(), "\n";
}
print "viewer after: ", $viewer->(), ", holder: ", $holder->()->{n}, "\n";
undef $holder;
print "after dropping the holder\n";

my $n = 0;
for my $i (1 .. 20000) {
    my $t = $i;
    my $a = sub { $t };
    my $b = sub { eval '$t' };
    $n++ if $a->() == $i;
}
print "short-lived pairs: $n\n";

sub takes { scalar @_ }
{ my $e = Obj->new("eval arg"); takes(eval '$e'); takes(eval { $e }); }
print "after eval args\n";
