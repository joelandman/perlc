#!/usr/bin/env perl
# Leak check, deep: objects of every shape (hash/array/scalar based),
# inheritance, accessors, nested objects, objects held in lexical
# containers, DESTROY, and objects created and dropped in loops. Each case:
# 2000 warm-up iterations, then 100000; RSS must grow by less than 1 MB.
use strict;
use warnings;

sub rss_kb {
    open my $fh, '<', '/proc/self/status' or return 0;
    while (<$fh>) { return $1 if /^VmRSS:\s+(\d+)/ }
    return 0;
}
sub leak_check {
    my ($name, $code) = @_;
    $code->() for 1 .. 2000;
    my $before = rss_kb();
    $code->() for 1 .. 100000;
    my $grow = rss_kb() - $before;
    print "$name: ", ($grow < 1024 ? "ok" : "leak ${grow}kB"), "\n";
}

my $destroyed = 0;
package Base;
sub new { my ($c, %a) = @_; my $s = bless {%a}, $c; $s->init; $s }
sub init { $_[0]{tags} = [] }
sub name { $_[0]{name} }
sub add_tag { push @{ $_[0]{tags} }, $_[1]; $_[0] }
sub DESTROY { $destroyed++ }
package Child;
our @ISA = ('Base');
sub init { my $s = shift; $s->SUPER::init; $s->{kids} = {} }
sub name { 'child:' . $_[0]->SUPER::name }
package ArrObj;
sub new { my ($c, @v) = @_; bless [@v], $c }
sub first { $_[0][0] }
sub DESTROY { $destroyed++ }
package ScalarObj;
sub new { my ($c, $v) = @_; bless \$v, $c }
sub get { ${ $_[0] } }
sub DESTROY { $destroyed++ }
package Tree;
sub new { my ($c, $v) = @_; bless { v => $v, kids => [] }, $c }
sub add { my ($s, $k) = @_; push @{ $s->{kids} }, $k; $k }
sub total { my $s = shift; my $t = $s->{v}; $t += $_->total for @{ $s->{kids} }; $t }

package main;
leak_check('hash_object', sub { my $o = Base->new(name => 'b'); $o->name });
leak_check('inherited', sub { my $o = Child->new(name => 'c'); $o->add_tag('x')->add_tag('y'); $o->name });
leak_check('array_object', sub { my $o = ArrObj->new(1, 2, 3); $o->first });
leak_check('scalar_object', sub { my $o = ScalarObj->new('v'); $o->get });
leak_check('tree', sub {
    my $t = Tree->new(1);
    my $k = $t->add(Tree->new(2));
    $k->add(Tree->new(3));
    $t->total;
});
leak_check('in_my_array', sub { my @objs = map { ArrObj->new($_) } 1 .. 3; scalar @objs });
leak_check('in_my_hash', sub { my %by = (a => Base->new(name => 'a'), b => Base->new(name => 'b')); $by{a}->name });
leak_check('loop_create', sub { my $n = 0; for my $i (1 .. 3) { my $o = Base->new(name => $i); $n += length $o->name } $n });
leak_check('ref_and_isa', sub { my $o = Child->new(name => 'z'); (ref($o) eq 'Child' && $o->isa('Base')) ? 1 : 0 });
package SelfArr;
sub new { my @self = (1, 2); bless \@self, $_[0] }
sub DESTROY { $destroyed++ }
package main;
sub mkref { my @a = (1 .. 5); return \@a }
leak_check('returned_ref', sub { my $r = mkref(); scalar @$r });
leak_check('blessed_self', sub { my $o = SelfArr->new; ref $o });
leak_check('ref_in_hash', sub { my %reg; { my @l = (1, 2); $reg{l} = \@l; } delete $reg{l}; 1 });
leak_check('string_eval_ref', sub { my @v = (1); my $r = eval '\@v'; scalar @$r });
print 'destroy ran: ', ($destroyed > 0 ? 'yes' : 'no'), "\n";
