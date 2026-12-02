# Operations on a `: shared` hash are atomic (D297): threads storing,
# reading, deleting and counting keys in one hash never corrupt it.
use strict;
use warnings;
use threads;
use threads::shared;
my %h : shared;
my @t = map {
    my $w = $_;
    threads->create(sub {
        for my $i (1 .. 2000) {
            $h{"w$w-$i"} = $i;
            delete $h{"w$w-" . ($i - 1)} if $i > 1;
            my $n = scalar keys %h;
        }
    });
} 1 .. 4;
$_->join for @t;
print join(",", map { "$_=$h{$_}" } sort keys %h), "\n";
