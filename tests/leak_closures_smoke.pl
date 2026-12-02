#!/usr/bin/env perl
# Leak check: closures and code refs. Each case: 2000 warm-up iterations,
# then 100000; RSS must grow by less than 1 MB.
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

sub twice { $_[0] * 2 }
leak_check('make_closure', sub { my $n = 5; my $c = sub { $n + $_[0] }; $c->(1) });
leak_check('named_code_ref', sub { my $f = \&twice; $f->(21) });
leak_check('closure_counter', sub { my $i = 0; my $inc = sub { ++$i }; $inc->() for 1 .. 3; $i });
