#!/usr/bin/env perl
# Deep pin for tied arrays: every method call is logged, so the exact call
# sequence (FETCHSIZE/FETCH per foreach iteration, one PUSH for a list,
# CLEAR/EXTEND/STORE for list assignment, STORESIZE for $#a = n, ...)
# is compared against perl, along with the values.
use strict;
use warnings;

package LA;
my @log;
sub lg { push @log, join(' ', @_) }
sub TIEARRAY  { my ($c, @i) = @_; lg('TIEARRAY', @i); bless { a => [@i] }, $c }
sub FETCH     { lg('FETCH', $_[1]); $_[0]{a}[$_[1]] }
sub STORE     { lg('STORE', $_[1], $_[2]); $_[0]{a}[$_[1]] = $_[2] }
sub FETCHSIZE { lg('FETCHSIZE'); scalar @{ $_[0]{a} } }
sub STORESIZE { lg('STORESIZE', $_[1]); $#{ $_[0]{a} } = $_[1] - 1 }
sub EXTEND    { lg('EXTEND', $_[1]) }
sub CLEAR     { lg('CLEAR'); @{ $_[0]{a} } = () }
sub PUSH      { my $s = shift; lg('PUSH', @_); push @{ $s->{a} }, @_ }
sub POP       { lg('POP'); pop @{ $_[0]{a} } }
sub SHIFT     { lg('SHIFT'); shift @{ $_[0]{a} } }
sub UNSHIFT   { my $s = shift; lg('UNSHIFT', @_); unshift @{ $s->{a} }, @_ }
sub SPLICE    { my $s = shift; my $o = shift; my $l = shift;
                lg('SPLICE', $o, $l, @_); splice @{ $s->{a} }, $o, $l, @_ }
sub EXISTS    { lg('EXISTS', $_[1]); exists $_[0]{a}[$_[1]] }
sub DELETE    { lg('DELETE', $_[1]); delete $_[0]{a}[$_[1]] }
sub UNTIE     { lg('UNTIE') }
sub DESTROY   { lg('DESTROY') }
sub total     { my $t = 0; $t += $_ for @{ $_[0]{a} }; $t }

package main;
sub step { my ($what, @vals) = @_; print "-- $what: @log", (@vals ? " => @vals" : ''), "\n"; @log = () }

my @a;
my $o = tie @a, 'LA', 10, 20, 30;
step('tie', ref($o), ref(tied @a));
my $x = $a[1];                  step('read', $x);
$x = $a[-1];                    step('negative', $x);
$a[3] = 40;                     step('store');
my $n = scalar(@a);             step('scalar', $n);
$n = $#a;                       step('lastidx', $n);
push @a, 50, 60;                step('push list');
$x = pop @a;                    step('pop', $x);
$x = shift @a;                  step('shift', $x);
unshift @a, 1, 2;               step('unshift list');
my @r = splice(@a, 1, 2, 'p', 'q');  step('splice', @r);
my $j = join(',', @a);          step('join', $j);
my @seen;
for my $e (@a) { push @seen, $e } step('foreach', @seen);
my @b = @a;                     step('copy', @b);
my ($first, @rest) = @a;        step('list assign', $first, scalar(@rest));
print "exists: ", (exists $a[1] ? 1 : 0), (exists $a[99] ? 1 : 0), "\n"; step('exists');
$x = delete $a[$#a];            step('delete last', $x);
$a[0]++;                        step('postinc');
$a[0] += 3;                     step('opassign');
$a[0] .= 'x';                   step('concat');
$_ = "<$_>" for @a;             step('foreach alias');
$#a = 1;                        step('setlast');
@a = (7, 8);                    step('assign list');
my $cnt = (@a = (1, 2, 3));     step('assign count', $cnt);
@a = ();                        step('assign empty');
print "empty\n" unless @a;      step('bool');
@a = (5, 6);
my @m = map { $_ * 10 } @a;     step('map', @m);
my @g = grep { $_ > 5 } @a;     step('grep', @g);
my @s = sort { $b <=> $a } @a;  step('sort', @s);
print 'total=', tied(@a)->total, "\n"; step('tied method');

# a tied array behind a reference
my $ref = \@a;
push @$ref, 9;                  step('ref push');
print "ref: $ref->[2] ", scalar(@$ref), "\n"; step('ref read');
sub sum_all { my $t = 0; $t += $_ for @{ $_[0] }; $t }
print 'sum=', sum_all(\@a), "\n"; step('sub over ref');

undef $o;
untie @a;                       step('untie');
print 'after untie n=', scalar(@a), "\n";

# tie my @x, and tie @$ref on an anonymous array
tie my @y, 'LA', 'u', 'v';      step('tie my');
print "y=@y\n";                 step('y read');
untie @y;                       step('untie my');
my $anon = [];
tie @$anon, 'LA';
push @$anon, 'k';
$anon->[1] = 'm';
print "anon=@$anon\n";          step('anon');
untie @$anon;                   step('untie anon');
