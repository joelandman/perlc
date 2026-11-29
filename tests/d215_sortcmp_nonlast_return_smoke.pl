#!/usr/bin/perl
# Smoke test for D215 item 1e: a NON-LAST `return` inside a `sort`
# comparator's `if` arm.
#
# Before the fix, perlc emitted the if-arm's `return` through emitStmt's
# real-return path, which produced `ret ptr` (a boxed PerlValue) inside the
# i64-returning comparator function — an LLVM verify error ("Function return
# type does not match operand type of return inst"). Now the comparator
# context converts the value with perl_to_int() so the real-return path
# emits ret i64, matching the trailing-return path (which already did this at
# the comparator's perl_to_int(cmpResult)). See the deep suite for breadth.
#
# No `use warnings`: real Perl's sort warnings under -w would land on stderr
# and break the byte-for-byte harness comparison; the semantics under test
# (the comparison result) are unaffected by the warnings pragma.
use strict;

my @failures;
sub check { my ($n, $ok) = @_; print $n, "=", ($ok ? "ok" : "FAIL"), "\n";
    push @failures, $n unless $ok; }

my @n = (5, 2, 8, 1, 9, 3);

# Numeric non-last return in the if-arm.
my @s1 = sort { if ($a < $b) { return -1 }; return 1; } @n;
check('sort_nonlast_ret_num', join(",", @s1) eq "1,2,3,5,8,9");

# String non-last return in the if-arm.
my @w = ('banana', 'apple', 'cherry', 'date');
my @s2 = sort { if ($a lt $b) { return -1 }; return 1; } @w;
check('sort_nonlast_ret_str', join(",", @s2) eq "apple,banana,cherry,date");

# A trailing if (D215 value-if path) is unaffected.
my @s3 = sort { if ($a < $b) { -1 } else { 1 } } @n;
check('sort_trailing_if_value', join(",", @s3) eq "1,2,3,5,8,9");

# A last-statement return (the value-if / trailing-return path) still works.
my @s4 = sort { return $a < $b ? -1 : 1; } @n;
check('sort_last_ret', join(",", @s4) eq "1,2,3,5,8,9");

if (@failures) {
    print "UNEXPECTED_FAILURES=", join(",", @failures), "\n";
    die "UNEXPECTED FAILURES: " . join(",", @failures) . "\n";
}
print "d215_sortcmp_nonlast_return_smoke_done\n";
