#!/usr/bin/perl
# In-depth test for D215 item 1e: non-last `return` inside a `sort`
# comparator's `if` arm (and related `return` shapes).
#
# Root cause: the sort comparator is an i64-returning LLVM function. The
# trailing `return` is captured as a block value and converted with
# perl_to_int() at the comparator's return — that always worked. But a
# `return` inside a NON-trailing if-arm goes through emitStmt's real-return
# path, which emitted `ret ptr` (a boxed PerlValue) instead of `ret i64`, an
# LLVM verify error ("Function return type does not match operand type of
# return inst"). The comparator context now sets comparatorI64Return_ so the
# real-return path wraps the value in perl_to_int().
#
# The deep suite forces the pool-parallel stable-merge path (bound 13005,
# >= default PERLC_AUTOPAR_MIN 8192) so the fix is exercised there too, and
# must stay byte-identical to sequential real perl.
#
# No bareword/array-ref address prints — only numbers and scalars.
use strict;
use warnings;

sub perm {
    my ($n) = @_;
    my @a = (0 .. $n - 1);
    for my $i (0 .. $n - 1) {
        my $j = ($i * 7919 + 13) % $n;
        @a[$i, $j] = @a[$j, $i];
    }
    return @a;
}

my $N = 13005;

# ── Non-last return in the if-arm, numeric (forces pool-parallel path) ──────
{
    my @a = perm($N);
    my @s = sort { if ($a <=> $b) { return ($a <=> $b) < 0 ? -1 : 1 }; return 0; } @a;
    print "n0=$s[0] n1=$s[1] nmid=$s[6500] nend=$s[-1]\n";
    my $ok = 1;
    for my $i (1 .. $#s) { $ok = 0 if $s[$i] < $s[$i - 1]; }
    print "n-sorted=$ok\n";
}

# ── Non-last return in the if-arm, string ──────────────────────────────────
{
    my @w;
    my @ord = perm($N);
    for my $i (0 .. $N - 1) { push @w, "k" . ($ord[$i] % 31); }
    my @s = sort { if ($a lt $b) { return -1 }; return 1; } @w;
    print "s0=$s[0] s1=$s[1] smid=$s[6500] send=$s[-1]\n";
}

# ── Else-and-elsif returns: multiple non-last returns in the comparator ─────
{
    my @a = perm($N);
    my @s = sort {
        if    ($a < $b) { return -1; }
        elsif ($a > $b) { return  1; }
        else            { return  0; }
    } @a;
    my $ok = 1;
    for my $i (1 .. $#s) { $ok = 0 if $s[$i] < $s[$i - 1]; }
    print "e0=$s[0] e1=$s[1] emid=$s[6500] eend=$s[-1] e-sorted=$ok\n";
}

# ── Nested if with a return, tie on a secondary key (stable) ────────────────
{
    my @pairs;
    my @ord = perm($N);
    for my $i (0 .. $N - 1) { push @pairs, [ $ord[$i] % 17, $i ]; }
    my @s = sort {
        if ($a->[0] == $b->[0]) { return $a->[1] <=> $b->[1]; }
        return ($a->[0] <=> $b->[0]) < 0 ? -1 : 1;
    } @pairs;
    my $ok = 1;
    for my $i (1 .. $#s) {
        $ok = 0 if $s[$i][0] < $s[$i - 1][0];
        $ok = 0 if $s[$i][0] == $s[$i - 1][0] && $s[$i][1] < $s[$i - 1][1];
    }
    print "st0=$s[0][0]:$s[0][1] stmid=$s[6500][0]:$s[6500][1] stend=$s[-1][0]:$s[-1][1] st-stable=$ok\n";
}

# ── Regression: trailing value-if (D215) and last-return still fine ─────────
{
    my @a = perm($N);
    my @s = sort { if ($a < $b) { -1 } else { 1 } } @a;
    print "t0=$s[0] t1=$s[1] tmid=$s[6500] tend=$s[-1]\n";
}

print "done\n";
