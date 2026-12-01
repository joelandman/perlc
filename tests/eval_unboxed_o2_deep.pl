#!/usr/bin/env perl
# perlc-flags: -O2
# Deep pin: unboxed i64/f64 locals written inside eval {} / eval STRING
# and read after the die — loops, nesting, retry loops, partial loop
# progress, eval values, and locals the eval only reads.
use strict;
use warnings;

my @out;

# 1. float accumulator, die mid-loop (the original div_zero_paren shape)
sub loop_die {
    my $sum = 0.0;
    eval {
        for my $k (0 .. 3) {
            my $dv = 2.0;
            $dv = 0.0 if $k == 2;
            $sum += 100 / $dv;
        }
    };
    return sprintf('sum=%.4f caught=%s', $sum, $@ ne '' ? 'yes' : 'no');
}
push @out, loop_die();

# 2. int counter across repeated evals in a loop
sub per_iter {
    my $s = 0;
    for my $i (1 .. 5) { eval { $s += $i; die "odd\n" if $i % 2; }; }
    return "per_iter=$s";
}
push @out, per_iter();

# 3. nested evals, outer and inner both die
sub nested {
    my $x = 0.5;
    my $n = 0;
    eval { eval { $x += 1; $n++; die "in\n"; }; $x += 2; $n += 10; die "out\n"; };
    return "nested x=$x n=$n";
}
push @out, nested();

# 4. retry until success (would loop forever if $tries reverted)
sub retry {
    my $tries = 0;
    my $ok    = 0;
    until ($ok) {
        eval { $tries++; die "again\n" if $tries < 4; $ok = 1; };
    }
    return "retry tries=$tries ok=$ok";
}
push @out, retry();

# 5. eval STRING (constant and dynamic)
sub estr {
    my $n = 0;
    eval q{ $n += 7; die "x\n" };
    my $m = 1.5;
    my $code = '$m *= 3; die "y\n"';
    eval $code;
    return "estr n=$n m=$m";
}
push @out, estr();

# 6. value of a successful eval, and a local only read inside
sub evval {
    my $x = 1.25;
    my $k = 4;
    my $r = eval { $x *= $k; $x };
    return "evval x=$x r=$r k=$k";
}
push @out, evval();

# 7. several unboxed vars, some updated before the die and some after
sub partial {
    my ($a, $b, $c) = (1, 2.5, 3);
    eval { $a = 10; $b = 20.25; die "stop\n"; $c = 30; };
    return "partial a=$a b=$b c=$c";
}
push @out, partial();

# 8. die from a called sub
sub thrower { die "deep\n" }
sub via_call {
    my $t = 0.0;
    eval { $t = 9.75; thrower(); $t = -1; };
    return sprintf('via_call t=%.2f err=%s', $t, $@);
}
push @out, via_call();

# 9. file-scope bare block
{
    my $acc = 0;
    for my $i (1 .. 4) { eval { $acc += $i * 1.5; die "z\n" if $i == 3; }; }
    push @out, "block acc=$acc";
}

print "$_\n" for @out;
