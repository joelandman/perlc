#!/usr/bin/env perl
# Leak check, deep: named subs with argument unpacking, list and scalar
# returns, lexical arrays/hashes in subs, loops and bare blocks, nested
# data, string ops, regex, sprintf, sort/map/grep, eval/die, local, hash
# ops, splice/each, wantarray. Each case: 2000 warm-up iterations, then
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

our $Global = 'g';
sub unpack_args { my ($x, $y, @rest) = @_; return $x + $y + @rest }
sub ctx { return wantarray ? (1, 2, 3) : 'scalar' }
sub nested { my $d = { list => [1, 2, 3], h => { x => [4, 5] } }; return $d->{h}{x}[1] }
sub loop_lexicals { my $t = 0; for my $i (1 .. 5) { my @x = ($i, $i); my %y = (k => $i); $t += @x + keys %y } return $t }
sub block_lexicals { my $t = 0; { my @a = (1, 2); my %h = (a => 1); $t = @a + keys %h } return $t }
sub hash_ops { my %h; $h{$_} = [$_] for 1 .. 5; delete $h{3}; my @k = sort keys %h; return scalar @k }
sub take_two { my @a = @_; my @t = splice(@a, 0, 2); return scalar @t }
sub pairs { my %h = (a => 1, b => 2); my $n = 0; while (my ($k, $v) = each %h) { $n += $v } return $n }
sub regex { my $s = 'abc123def456'; my @m = $s =~ /(\d+)/g; (my $t = $s) =~ s/\d/N/g; return scalar(@m) + length $t }
sub fmt { my $s = ''; $s .= sprintf('%03d', $_) for 1 .. 10; return length $s }
sub smg { my @s = sort { $a <=> $b } grep { $_ % 2 } map { $_ * 3 } 1 .. 20; return scalar @s }
sub trap { my $r = eval { die "boom\n"; 1 }; return defined $r ? 1 : 0 }
sub trap_obj { my $r = eval { die { code => 42 } }; return ref($@) ? $@->{code} : 0 }
sub localized { local $Global = 'l'; return length $Global }
sub reversed { my @r = reverse 1 .. 10; my $s = reverse 'abc'; return @r + length $s }
sub joined { my %h = (a => 1, b => 2, c => 3); return join ',', map { "$_=$h{$_}" } sort keys %h }

leak_check('arg_unpack', sub { unpack_args(1, 2, 3, 4) });
leak_check('list_context', sub { my @r = ctx(); scalar @r });
leak_check('scalar_context', sub { my $r = ctx(); length $r });
leak_check('nested_data', sub { nested() });
leak_check('loop_lexicals', sub { loop_lexicals() });
leak_check('block_lexicals', sub { block_lexicals() });
leak_check('hash_ops', sub { hash_ops() });
leak_check('splice', sub { take_two(1 .. 5) });
leak_check('each', sub { pairs() });
leak_check('regex', sub { regex() });
leak_check('sprintf', sub { fmt() });
leak_check('sort_map_grep', sub { smg() });
leak_check('eval_die', sub { trap() });
leak_check('die_object', sub { trap_obj() });
leak_check('local', sub { localized() });
leak_check('reverse', sub { reversed() });
leak_check('join_keys', sub { length joined() });
