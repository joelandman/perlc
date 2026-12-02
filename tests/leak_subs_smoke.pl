#!/usr/bin/env perl
# Leak check: subs and lexical containers. Each case: 2000 warm-up
# iterations, then 100000; RSS must grow by less than 1 MB.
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

sub with_array { my @a = (1 .. 20); return scalar @a }
sub with_hash { my %h = map { $_ => 1 } 1 .. 10; return scalar keys %h }
sub list_ret { return (1, 2, 3, 4) }

leak_check('my_array', sub { with_array() });
leak_check('my_hash', sub { with_hash() });
leak_check('list_return', sub { my @r = list_ret(); scalar @r });
leak_check('strings', sub { my $s = join(',', map { "x$_" } 1 .. 10); my @p = split /,/, $s; scalar @p });
