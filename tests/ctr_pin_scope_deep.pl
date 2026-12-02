# Container lifetime (D294): a named sub defined inside a block keeps that
# block's container alive (perl's sub captures it); one defined elsewhere
# does not. `local` on an element of a lexical array/hash restores before
# the container dies, on every exit (fall-through, return, die, last).
# \@ / \% / \[@%] prototypes pass references, and a kept reference keeps
# the container alive until it is dropped.
use strict;
use warnings;
package Obj;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;

{
    my @static = (Obj->new("static, captured by a named sub"));
    sub peek_static { scalar @static }
}
print "static still there: ", peek_static(), "\n";

our %reg;
sub register { $reg{$_[0]} = 1 }
sub uses_name { my %reg = (k => Obj->new("lexical %reg")); return scalar keys %reg }
uses_name(); print "after uses_name\n";

sub local_return { my @a = (Obj->new("a0"), 2); local $a[0] = "tmp"; return "r=$a[0]" }
print local_return(), "\n";
sub local_hash { my %h = (o => Obj->new("h.o")); local $h{o} = "x"; $h{o} }
print "hash local: ", local_hash(), "\n";
sub local_die { my @a = (Obj->new("die path")); local $a[0] = 1; die "out\n" }
eval { local_die() }; print "caught: $@";
for my $i (1 .. 2) {
    my @l = (Obj->new("loop $i"));
    local $l[0] = "t";
    last if $i == 1;
}
print "after loop\n";
{
    my @outer = (Obj->new("outer elem"), "keep");
    { local $outer[1] = "inner"; print "inside: $outer[1]\n"; }
    print "restored: $outer[1]\n";
}
print "after block\n";

sub refcount_arr(\@) { scalar @{ $_[0] } }
sub refcount_hash(\%) { scalar keys %{ $_[0] } }
sub kind(\[@%]) { ref $_[0] }
my @pa = (1, 2, 3); my %ph = (a => 1);
print "protos: ", refcount_arr(@pa), " ", refcount_hash(%ph), " ", kind(@pa), " ", kind(%ph), "\n";
my $kept;
sub keep(\@) { $kept = $_[0] }
sub make_kept { my @k = (Obj->new("kept via \\@ prototype")); keep(@k); return }
make_kept(); print "kept alive: ", scalar(@$kept), "\n";
undef $kept; print "after undef\n";
sub mypush(\@@) { my $r = shift; push @$r, @_ }
my @into = (1); mypush(@into, 2, 3); print "mypush: @into\n";
my $ar = [9]; mypush(@$ar, 10); print "deref arg: @$ar\n";
