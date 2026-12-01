#!/usr/bin/env perl
# Deep pin for tied hashes: every method call is logged, so the exact call
# sequence (FIRSTKEY/NEXTKEY then FETCH for values and list copies, the
# each iterator, SCALAR, CLEAR then STORE for list assignment, ...) is
# compared against perl, along with the values.
use strict;
use warnings;

package LH;
my @log;
sub lg { push @log, join(' ', @_) }
sub TIEHASH  { my ($c, %i) = @_; lg('TIEHASH', map { "$_=$i{$_}" } sort keys %i);
               bless { h => {%i}, it => [] }, $c }
sub FETCH    { lg('FETCH', $_[1]); $_[0]{h}{$_[1]} }
sub STORE    { lg('STORE', $_[1], $_[2]); $_[0]{h}{$_[1]} = $_[2] }
sub EXISTS   { lg('EXISTS', $_[1]); exists $_[0]{h}{$_[1]} }
sub DELETE   { lg('DELETE', $_[1]); delete $_[0]{h}{$_[1]} }
sub CLEAR    { lg('CLEAR'); %{ $_[0]{h} } = () }
sub FIRSTKEY { lg('FIRSTKEY'); my @k = sort keys %{ $_[0]{h} }; $_[0]{it} = \@k; shift @k }
sub NEXTKEY  { lg('NEXTKEY', $_[1]); shift @{ $_[0]{it} } }
sub SCALAR   { lg('SCALAR'); scalar %{ $_[0]{h} } }
sub UNTIE    { lg('UNTIE') }
sub DESTROY  { lg('DESTROY') }
sub size     { scalar keys %{ $_[0]{h} } }

package main;
sub step { my ($what, @vals) = @_; print "-- $what: @log", (@vals ? " => @vals" : ''), "\n"; @log = () }

my %h;
my $o = tie %h, 'LH', a => 1, b => 2;
step('tie', ref($o), ref(tied %h));
my $x = $h{a};                  step('read', $x);
my $k = 'b';
$x = $h{$k};                    step('read var key', $x);
$h{c} = 3;                      step('store');
$h{$k} = 22;                    step('store var key');
print exists $h{b} ? "y\n" : "n\n"; step('exists');
print exists $h{zz} ? "y\n" : "n\n"; step('exists missing');
$x = delete $h{b};              step('delete', $x);
my @k = keys %h;                step('keys', @k);
my @v = values %h;              step('values', @v);
while (my ($kk, $vv) = each %h) { push @log, "<$kk=$vv>" } step('each');
my %c = %h;                     step('list copy', map { "$_=$c{$_}" } sort keys %c);
print scalar(%h) ? "t\n" : "f\n"; step('scalar');
print "nonempty\n" if %h;       step('bool');
my $n = keys %h;                step('count', $n);
$h{a}++;                        step('postinc');
$h{a} .= 'x';                   step('concat');
$h{c} += 5;                     step('opassign');
my @seen;
for my $q (sort keys %h) { push @seen, "$q:$h{$q}" } step('foreach keys', @seen);
print 'size=', tied(%h)->size, "\n"; step('tied method');

# through a reference and a sub
my $r = \%h;
$r->{d} = 4;                    step('ref store');
print "ref read: $r->{d}\n";    step('ref read');
sub put { my ($hr, %kv) = @_; $hr->{$_} = $kv{$_} for sort keys %kv }
put(\%h, e => 5, f => 6);       step('sub store');
print exists $r->{e} ? "e\n" : "no e\n"; step('ref exists');

%h = (z => 26, y => 25);        step('assign list');
%h = ();                        step('assign empty');
print scalar(keys %h), "\n";    step('empty count');

undef $o;
untie %h;                       step('untie');
print 'after untie: ', join(',', %h), "\n";

# tie my %x and tie %$ref on an anonymous hash
tie my %t, 'LH';                step('tie my');
$t{q} = 'w';                    step('my store');
print "t=$t{q}\n";              step('my read');
untie %t;                       step('untie my');
my $anon = {};
tie %$anon, 'LH', k => 'v';     step('tie anon');
print "anon=$anon->{k} ", join(',', keys %$anon), "\n"; step('anon read');
untie %$anon;                   step('untie anon');
