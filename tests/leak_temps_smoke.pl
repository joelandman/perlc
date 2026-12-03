#!/usr/bin/env perl
# Leak check, smoke (D299): statement temporaries that leaked on every
# execution — `print "$x\n"`, printf, split/substr/index/match on an
# interpolated string. 2000 warm-up iterations, then 100000; RSS must
# grow by less than 1 MB.
use strict;
use warnings;
sub rss_kb {
    open my $fh, '<', '/proc/self/status' or return 0;
    while (<$fh>) { return $1 if /^VmRSS:\s+(\d+)/ }
    return 0;
}
open(my $null, '>', '/dev/null') or die;
my $prev = select($null);
my $i = 0;
my $code = sub {
    $i++;
    print "$i\n"; printf "%d\n", $i;
    my @f = split /,/, "a,b,$i"; my $s = substr("hello$i", 1, 2);
    my $x = index("abc$i", "c"); my ($m) = "ab$i" =~ /(\d+)/;
};
$code->() for 1 .. 2000;
my $before = rss_kb();
$code->() for 1 .. 100000;
my $grow = rss_kb() - $before;
select($prev);
print "temps: ", ($grow < 1024 ? "ok" : "leak ${grow}kB"), "\n";
