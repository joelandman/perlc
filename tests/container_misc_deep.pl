#!/usr/bin/env perl
# Deep pin for the container fixes landed with tied arrays/hashes:
#  - `$#a = N` / `$#{$r} = N` truncate and extend (was a silent no-op)
#  - a sub whose last statement is splice/each returns the whole list in
#    list context and perl's scalar value in scalar context
#  - `scalar keys %$r` / `scalar keys %{EXPR}` / `scalar values %{EXPR}`
#    (a parse error, or 0)
#  - `exists $_[0]->{k}` / `exists $a[0]->[i]` / `exists $h{k}->{x}`
#    (tested the element itself, not the key)
use strict;
use warnings;

my @out;

# $#a = N
my @a = (1 .. 6);
$#a = 2;          push @out, "trunc=@a";
$#a = 4;          push @out, 'extend=' . scalar(@a) . ' last=' . (defined $a[4] ? $a[4] : 'undef');
$#a = -1;         push @out, 'empty=' . scalar(@a);
my $r = [1 .. 4];
$#{$r} = 0;       push @out, "deref=@$r";
$#$r = 2;         push @out, 'deref2=' . scalar(@$r);
my $last = ($#a = 1);
push @out, "value=$last n=" . scalar(@a);

# subs ending in splice
sub sp_mid { splice @{ $_[0] }, 1, 2 }
my @s = (1 .. 5);
my @l = sp_mid(\@s);
push @out, "sp list=@l left=@s";
my $sc = sp_mid([10, 20, 30, 40]);
push @out, "sp scalar=$sc";
sub sp_ret { my @x = (5, 6, 7); return splice(@x, 1) }
my @rl = sp_ret();
my $rs = sp_ret();
push @out, "sp return=@rl scalar=$rs";
sub sp_repl { splice @{ $_[0] }, 0, 1, 'a', 'b' }
my @t = (1, 2);
my @gone = sp_repl(\@t);
push @out, "sp repl=@gone now=@t";

# subs ending in each
sub nx { each %{ $_[0] } }
my %one = (only => 'v');
my @p = nx(\%one);
push @out, "each list=@p";
my $k = nx({ key => 'val' });
push @out, "each scalar=$k";
my %many = (a => 1, b => 2, c => 3);
my @all;
while (my @kv = nx(\%many)) { push @all, "$kv[0]=$kv[1]" }
push @out, 'each loop=' . join(',', sort @all);

# scalar keys / values of a reference
my $h = { a => 1, b => 2, c => 3 };
push @out, 'keys ref=' . scalar(keys %$h) . ' ' . scalar(keys %{$h});
sub nkeys { my $n = scalar keys %{ $_[0] }; $n }
push @out, 'keys sub=' . nkeys($h) . ' ' . nkeys({});
push @out, 'values ref=' . scalar(values %{$h});
my %named = (x => 1);
push @out, 'keys named=' . scalar(keys %named);

# exists on an element that is a reference
sub ex { exists $_[0]->{ $_[1] } }
push @out, 'ex sub=' . join('', map { ex($h, $_) ? 1 : 0 } qw(a b z));
my @rows = ([1, 2], [3]);
push @out, 'ex row=' . (exists $rows[0]->[1] ? 1 : 0) . (exists $rows[1]->[1] ? 1 : 0);
my %deep = (k => { x => 1 });
push @out, 'ex hash=' . (exists $deep{k}->{x} ? 1 : 0) . (exists $deep{k}->{y} ? 1 : 0);
sub ex2 { exists $_[0]->{a}->{b} }
push @out, 'ex chain=' . (ex2({ a => { b => 1 } }) ? 1 : 0) . (ex2({ a => {} }) ? 1 : 0);
sub del { delete $_[0]->{ $_[1] } }
my %d = (q => 9, w => 8);
push @out, 'del=' . del(\%d, 'q') . ' left=' . join(',', sort keys %d);

print "$_\n" for @out;
