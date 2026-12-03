#!/usr/bin/env perl
# Leak check, deep (D299): each shape that leaked a temporary per
# execution. 2000 warm-up iterations, then 100000; RSS must grow by less
# than 1 MB.
use strict;
use warnings;
use feature 'say';
sub rss_kb {
    open my $fh, '<', '/proc/self/status' or return 0;
    while (<$fh>) { return $1 if /^VmRSS:\s+(\d+)/ }
    return 0;
}
open(my $null, '>', '/dev/null') or die;
sub leak_check {
    my ($name, $code) = @_;
    $code->() for 1 .. 2000;
    my $before = rss_kb();
    $code->() for 1 .. 100000;
    my $grow = rss_kb() - $before;
    print "$name: ", ($grow < 1024 ? "ok" : "leak ${grow}kB"), "\n";
}
sub f { return "v$_[0]" }
sub fh { return $null }
my @a = (1 .. 5);
my %h = (a => 1, b => 2);
my $n = 0;
leak_check('print interp', sub { $n++; my $p = select($null); print "$n\n"; say "s$n"; print f($n); select($p) });
leak_check('print fh', sub { $n++; print $null "x$n\n"; print {fh()} "y$n\n"; print {$null} f($n), "\n" });
leak_check('printf', sub { $n++; printf $null "%d %s\n", $n, "z$n"; printf {$null} "%s\n", f($n) });
leak_check('split', sub { $n++; my @s = split /,/, "a,b,$n"; my @t = split(",", "c,$n", 2); my $c = split /,/, "d,$n" });
leak_check('split in list', sub { $n++; my @p = (split(/,/, "x,y"), $n); my $j = join "-", split /,/, "a,$n" });
leak_check('substr', sub { $n++; my $s = substr("hello$n", 1, 2); my $t = substr("ab$n", 1) });
leak_check('index', sub { $n++; my $x = index("abc$n", "c"); my $y = rindex("aba$n", "a") });
leak_check('match list', sub { $n++; my ($m) = "ab$n" =~ /(\d+)/; my @all = "a1b2$n" =~ /(\d)/g; my $c = () = "1a2$n" =~ /\d/g });
leak_check('tr', sub { $n++; my $r = "ab$n" =~ tr/a/b/r; my $k = (my $t = "aa$n") =~ tr/a//; });
leak_check('scalar grep/map', sub { $n++; my $g = grep { $_ > 2 } @a; my $m = map { ($_, $_) } @a; my $k = grep { $_ } @h{qw(a b)} });
leak_check('slices', sub { my $y = @a[0, 1]; my $z = @{[1, 2]}[1]; my @w = @{[3, 4]}[0, 1]; my $v = @h{qw(a b)} });
leak_check('deref temps', sub { my $x = shift @{[7, 8]}; my $y = pop @{[1, 2]}; my @s = splice(@{[1, 2, 3]}, 1) });
leak_check('hash self assign', sub { my %c = (z => 1); %c = (%c, y => 2); %c = (a => 1, %c) });
