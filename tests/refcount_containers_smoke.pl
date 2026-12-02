#!/usr/bin/env perl
# A lexical my @a / my %h is refcounted: a \@a ref keeps it alive past its
# scope, and it is freed (DESTROY runs) when the last ref goes.
use strict;
use warnings;

package G;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "  D$_[0]{n}\n" }

package main;
sub mk { my @a = (G->new("ret"), 2); return \@a }
my $r = mk();
print "len ", scalar(@$r), "\n";
undef $r;
print "after undef\n";
my %keep;
{ my %h = (g => G->new("kept")); $keep{h} = \%h; }
print "kept ", ref($keep{h}{g}), "\n";
delete $keep{h};
print "end\n";
