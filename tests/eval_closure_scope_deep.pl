# Eval-only names in closures (D290): the eval sees the declaring scope's
# variable only while that scope runs; after it exits, undef. A name the
# closure body itself uses is captured as usual. Covers a returned closure,
# a loop scope, a nested block, an object (its DESTROY runs at the scope
# exit, since nothing captured it), and file-scope variables (never left).
use strict;
use warnings;
no warnings 'closure';
package Obj;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
sub show { my $v = shift; defined $v ? $v : "undef" }

sub maker { my $z = shift; return sub { show(eval '$z') } }
my $m = maker("zz");
print "returned closure: ", $m->(), "\n";

sub keeper { my $z = shift; return sub { my $u = $z; show(eval '$z') } }
print "body uses it: ", keeper("kept")->(), "\n";

my @subs;
for my $i (1 .. 2) {
    my $label = "iter$i";
    push @subs, sub { show(eval '$label') };
    print "in loop: ", $subs[-1]->(), "\n";
}
print "after loop: ", join(",", map { $_->() } @subs), "\n";

my $c;
{
    my $obj = Obj->new("held-only-by-eval");
    $c = sub { my $o = eval '$obj'; ref $o ? $o->{n} : "undef" };
    print "inside block: ", $c->(), "\n";
}
print "after block: ", $c->(), "\n";

my $top = "file-scope";
my $f = sub { show(eval '$top') };
print "file scope: ", $f->(), "\n";
