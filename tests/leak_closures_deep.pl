#!/usr/bin/env perl
# Leak check, deep: closures capturing scalars, closure factories, code
# refs stored in containers, callbacks, recursion through a closure
# (cycle broken with undef), sort/map/grep blocks, string-returning code
# refs, dispatch tables, and closures capturing arrays/hashes (freed when
# the closure dies), nested closures, s///e and sort captures. Each case: 2000 warm-up iterations, then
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
leak_check('capture_array', sub { my @a = (1, 2, 3); my $c = sub { scalar @a }; $c->() });
leak_check('capture_hash', sub { my %h = (a => 1, b => 2); my $c = sub { join ',', sort keys %h }; length $c->() });
leak_check('closure_factory_array', sub { my $mk = sub { my @list = @_; return sub { scalar @list } }; my $f = $mk->(1, 2, 3); $f->() });
leak_check('nested_capture', sub { my @l = (1, 2); my $o = sub { my $i = sub { scalar @l }; $i->() }; $o->() });
leak_check('subst_e_capture', sub { my @rep = ('X', 'Y'); my $i = 0; (my $t = 'a1b2') =~ s/\d/$rep[$i++]/ge; length $t });
leak_check('sort_capture', sub { my %rank = (a => 2, b => 1, c => 3); my @s = sort { $rank{$a} <=> $rank{$b} } keys %rank; scalar @s });
leak_check('ref_and_capture', sub { my @x = (1, 2); my $r = \@x; my $c = sub { scalar(@$r) + scalar(@x) }; $c->() });
leak_check('eval_closure', sub { my %h = (a => 1); my $c = sub { eval '1' }; $c->() + keys %h });
