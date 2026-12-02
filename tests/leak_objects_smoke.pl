#!/usr/bin/env perl
# Leak check: objects. Each case runs 2000 warm-up iterations, then 100000
# more; the process RSS (/proc/self/status) must grow by less than 1 MB.
# perl never grows here, so every line is "ok" under both.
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

package Point;
sub new { my ($c, %a) = @_; bless { x => $a{x}, y => $a{y} }, $c }
sub x { $_[0]{x} }
sub sum { $_[0]{x} + $_[0]{y} }
sub DESTROY { }

package main;
leak_check('new_and_drop', sub { my $p = Point->new(x => 1, y => 2); $p->x });
leak_check('method_calls', sub { my $p = Point->new(x => 3, y => 4); $p->sum + $p->x });
leak_check('object_in_hash', sub { my %reg = (p => Point->new(x => 1, y => 1)); $reg{p}->sum });
