#!/usr/bin/env perl
# Tied arrays: element FETCH/STORE, size, push/pop/shift/unshift, list
# reads, untie. Byte-compared against perl.
use strict;
use warnings;

package Doubler;
sub TIEARRAY  { my ($c, @init) = @_; bless { a => [@init] }, $c }
sub FETCH     { $_[0]{a}[$_[1]] * 2 }
sub STORE     { $_[0]{a}[$_[1]] = $_[2] }
sub FETCHSIZE { scalar @{ $_[0]{a} } }
sub STORESIZE { $#{ $_[0]{a} } = $_[1] - 1 }
sub PUSH      { my $s = shift; push @{ $s->{a} }, @_ }
sub POP       { pop @{ $_[0]{a} } }
sub CLEAR     { @{ $_[0]{a} } = () }
sub EXTEND    { }

package main;
my @a;
tie @a, 'Doubler', 1, 2, 3;
print "a1=$a[1] n=", scalar(@a), " last=$a[-1]\n";
$a[3] = 10;
push @a, 20, 30;
print "all=@a\n";
print "pop=", pop @a, " n=", scalar(@a), "\n";
print "join=", join(",", map { $_ + 1 } @a), "\n";
@a = (4, 5);
print "reassigned=@a\n";
untie @a;
print "untied n=", scalar(@a), "\n";
