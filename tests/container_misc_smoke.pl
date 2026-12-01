#!/usr/bin/env perl
# Container fixes found while landing tied arrays/hashes: $#a = N,
# subs ending in splice/each, scalar keys %$ref, exists $_[0]->{k}.
use strict;
use warnings;

my @a = (1 .. 5);
$#a = 1;
print "truncated=@a n=", scalar(@a), "\n";

sub take2 { splice @{ $_[0] }, 0, 2 }
my @src = (7, 8, 9);
my @got = take2(\@src);
print "splice list=@got left=@src\n";

sub next_pair { each %{ $_[0] } }
my %one = (k => 'v');
my @pair = next_pair(\%one);
print "each list=@pair\n";

my $h = { a => 1, b => 2 };
my $n = scalar keys %$h;
my $m = scalar keys %{$h};
print "scalar keys=$n $m\n";

sub has { exists $_[0]->{ $_[1] } }
print "exists=", (has($h, 'a') ? 1 : 0), (has($h, 'z') ? 1 : 0), "\n";
