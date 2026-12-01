#!/usr/bin/env perl
# Subs and methods named m/s/y/q/tr/qq/qw/qr/qx: after `sub`, `->` or
# `&` the word is a name, not a quote-like operator. Class->can works.
use strict;
use warnings;

package Q;
sub new { bless {}, shift }
sub m  { 'm' . ($_[1] // '') }
sub s  { 's' }
sub y  { 'y' }
sub q  { 'q' }
sub tr { 'tr' }

package main;
my $o = Q->new;
print join(',', $o->m(1), $o->s, $o->y, $o->q, $o->tr), "\n";
print Q->m(2), ' ', Q::s(), "\n";
print Q->can('s') ? "can\n" : "cannot\n";
my $str = 'aXb';
(my $t = $str) =~ s/X/-/;
print "$t\n";
print "match\n" if $str =~ m{X};
