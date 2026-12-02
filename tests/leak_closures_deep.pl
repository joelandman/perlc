#!/usr/bin/env perl
# Leak check, deep: closures capturing scalars, closure factories, code
# refs stored in containers, callbacks, recursion through a closure
# (cycle broken with undef), sort/map/grep blocks, string-returning code
# refs, and dispatch tables. Each case: 2000 warm-up iterations, then
# 100000; RSS must grow by less than 1 MB.
use strict;
use warnings;

sub rss_kb {
    open my $fh, '<', '/proc/self/status' or return 0;
    while (<$fh>) { return $1 if /^VmRSS:\s+(\d+)/ }
    return 0;
}
sub leak_check {
    my ($name, $code) = @_;
    $code->() for 1 .. 2000;
    my $before = rss_kb();
    $code->() for 1 .. 100000;
    my $grow = rss_kb() - $before;
    print "$name: ", ($grow < 1024 ? "ok" : "leak ${grow}kB"), "\n";
}

sub make_adder { my $n = shift; return sub { $n + shift } }
sub apply { my ($f, @args) = @_; return $f->(@args) }
sub add { $_[0] + $_[1] }
sub mul { $_[0] * $_[1] }

leak_check('factory', sub { my $add3 = make_adder(3); $add3->(4) });
leak_check('callback', sub { apply(sub { join '-', @_ }, 1, 2, 3) });
leak_check('code_ref_list', sub { my $s = 0; $s += $_->(2) for (sub { $_[0] }, sub { $_[0] * 2 }); $s });
leak_check('dispatch_table', sub { my $t = { add => \&add, mul => \&mul }; $t->{add}->(2, 3) + $t->{mul}->(2, 3) });
leak_check('recursion', sub {
    my $fact;
    $fact = sub { my $n = shift; $n <= 1 ? 1 : $n * $fact->($n - 1) };
    my $r = $fact->(6);
    undef $fact;
    $r;
});
leak_check('string_result', sub { my $greet = sub { "hello, $_[0]" }; length $greet->('world') });
leak_check('sort_block', sub { my @s = sort { $b <=> $a } (3, 1, 2); $s[0] });
leak_check('map_grep_blocks', sub { my @r = grep { $_ > 2 } map { $_ * 2 } 1 .. 5; scalar @r });
leak_check('shared_capture', sub {
    my $total = 0;
    my $add = sub { $total += shift };
    my $get = sub { $total };
    $add->($_) for 1 .. 3;
    $get->();
});
