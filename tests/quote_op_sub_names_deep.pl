#!/usr/bin/env perl
# Deep pin: subs/methods named like quote operators (m s y q qq qw qr tr qx)
# declared, called as methods, class methods, &-calls, code refs, dynamic
# method names, can(); and the real quote operators still work next to them.
use strict;
use warnings;

package Obj;
sub new { my ($c, %a) = @_; bless {%a}, $c }
sub m  { my $s = shift; "m(" . join('|', @_) . ")" }
sub s  { $_[0]{s} // 'S' }
sub y  { 'Y' }
sub q  { 'Q' }
sub qq { 'QQ' }
sub qw { 'QW' }
sub qr { 'QR' }
sub tr { 'TR' }
sub qx { 'QX' }
sub x  { 'X' }

package Kid;
our @ISA = ('Obj');
sub y { 'kid-Y' }

package main;
my @out;
my $o = Obj->new(s => 'custom');
push @out, join ',', $o->m(1, 2), $o->s, $o->y, $o->q, $o->qq, $o->qw,
                     $o->qr, $o->tr, $o->qx, $o->x;

# class methods and inheritance
push @out, join ',', Obj->m('c'), Kid->y, Kid->q, Kid->new->s;

# fully qualified and &-calls
push @out, join ',', Obj::q(), Obj::tr(), &Obj::y(), &Obj::qw();

# code refs
my $r1 = \&Obj::s;
my $r2 = \&Obj::qr;
push @out, join ',', $r1->({}), $r2->();

# dynamic method names
for my $meth (qw(m s y q tr)) { push @out, "dyn $meth=" . $o->$meth('d'); }

# can() on objects and class names, through @ISA
push @out, join ',', map { Kid->can($_) ? "$_:yes" : "$_:no" } qw(m s y q tr nope);
push @out, Kid->can('y')->() . ' ' . Obj->can('y')->();
push @out, ($o->can('qq') ? 'obj-can' : 'obj-cannot');
push @out, (Nowhere->can('m') ? 'nowhere-can' : 'nowhere-undef');

# hash keys spelled like the operators
my %h = (m => 1, s => 2, y => 3, q => 4, tr => 5, qq => 6, qw => 7, qr => 8);
push @out, join ',', map { "$_=$h{$_}" } sort keys %h;
push @out, $h{s} + $h{y} + $h{m};

# the real operators still work right after these names
my $str = 'hello world';
(my $a1 = $str) =~ s/world/perl/;
(my $a2 = $str) =~ tr/a-z/A-Z/;
(my $a3 = $str) =~ y/lo/01/;
my @w  = qw(a b c);
my $re = qr/(w\w+)/;
my ($cap) = $str =~ $re;
push @out, join '|', $a1, $a2, $a3, "@w", $cap, q{single}, qq{dbl $w[1]};
push @out, ($str =~ m/hello/ ? 'm-ok' : 'm-bad'), ($str =~ m{World}i ? 'mi-ok' : 'mi-bad');
push @out, qq {braced <$w[0]>}, qq (paren <$w[2]>);
my $hq = { qq => 'k1', qw => 'k2' };
push @out, "$hq->{qq} $hq->{qw}";
my $v = 6;
push @out, ($v & 3), ($v &3);

print "$_\n" for @out;
