#!/usr/bin/env perl
# Deep pin: bare blocks as run-once loops — unlabelled and labelled last /
# next / redo, nesting inside real loops, a labelled outer loop reached
# from inside a bare block, bare blocks in subs, and the value of if/else
# blocks (which are NOT loops: last there leaves the enclosing loop).
use strict;
use warnings;

my @out;
sub classify {
    my $n = shift;
    my $r;
    CASE: {
        $r = 'neg',  last CASE if $n < 0;
        $r = 'zero', last CASE if $n == 0;
        $r = 'small', last if $n < 10;
        $r = 'big';
    }
    return $r;
}
push @out, join ',', map { classify($_) } (-1, 0, 5, 50);

my $tries = 0;
{
    $tries++;
    redo if $tries < 3;
}
push @out, "redo tries=$tries";

for my $i (1 .. 4) {
    {
        next if $i % 2;          # leaves the bare block only
        push @out, "even $i";
    }
    push @out, "after block $i";
    last if $i == 3;             # if-body: leaves the for loop
}

OUTER: for my $i (1 .. 3) {
    {
        next OUTER if $i == 2;   # labelled: continues the for loop
        push @out, "bare in $i";
    }
    push @out, "tail $i";
}

my @found;
for my $w (qw(apple box cat)) {
    FIND: {
        for my $c (split //, $w) {
            if ($c eq 'a') { push @found, $w; last FIND; }
        }
        push @found, "no-a:$w";
    }
}
push @out, "found=@found";

my $n = 0;
while (1) { $n++; { last if $n < 3; } last if $n >= 3; }
push @out, "while n=$n";

print "$_\n" for @out;
