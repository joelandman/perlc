#!/usr/bin/perl
# Deep test for Sub::Util::set_subname (Feature 3a — mojolicious
# Mojo::BaseUtil::monkey_patch). Exercises:
#   * set_subname returns its 2nd argument (the code ref) *unchanged*
#     (identity preserved: `$r == $code`), never a clone;
#   * several subs installed through distinct named globs;
#   * latest-wins: re-assigning a glob with a new set_subname'd sub
#     swaps the callable behavior (perl's `*{...} = ...` semantics);
#   * the returned ref is still callable, with its original body.
use strict;
use warnings;
no warnings 'redefine';   # reassigning a glob redefines its sub; perl warns at
                          # runtime here, perlc does not — orthogonal to set_subname.
use Sub::Util qw(set_subname);
no strict 'refs';

my @fails;
sub check {
    my ($name, $ok) = @_;
    print "$name=", ($ok ? 'ok' : 'FAIL'), "\n";
    push @fails, $name unless $ok;
}

# --- 1. identity: the returned ref is the same scalar ref we passed in ---
my $a = sub { 'A' };
my $b = sub { 'B' };
my $r1 = set_subname("mod_a", $a);
my $r2 = set_subname("mod_b", $b);
check('ident_a', $r1 == $a);
check('ident_b', $r2 == $b);
# and reassigning doesn't change the original ref's identity
check('ident_again', set_subname("again", $a) == $a);

# --- 2. the passthrough body is still callable, unchanged ---
check('call_a', $r1->() eq 'A');
check('call_b', $r2->() eq 'B');

# --- 3. several subs installed through distinct named globs ---
my $dx_body = sub { $_[0] * 2 };
*{"D::x"} = set_subname("D::x", $dx_body);
*{"D::y"} = set_subname("D::y", sub { $_[0] + 100 });
check('glob_x', D::x(21) == 42);
check('glob_y', D::y(1) == 101);

# --- 4. latest-wins: reassigning a glob swaps the callable ---
*{"D::x"} = set_subname("D::x_v2", sub { $_[0] * 3 });
check('latest_wins', D::x(21) == 63);
# the earlier body still works through its own captured ref
check('orig_still_42', &$dx_body(21) == 42);

# --- 5. identity preserved even when threaded through another sub ---
sub wrap { my $c = shift; return set_subname("wrapped", $c); }
my $orig = sub { 'wrapped_body' };
my $thru = wrap($orig);
check('threaded_ident', $thru == $orig);
check('threaded_call', $thru->() eq 'wrapped_body');

# --- 6. set_subname's name is ignored by perlc (passthrough semantics),
#     so a no-side-effect string arg is simply discarded ---
my $c3 = sub { 'C' };
my $discarded = "D::z";   # evaluated then thrown away
my $r3 = set_subname($discarded, $c3);
check('discard_ident', $r3 == $c3);
check('discard_call', $r3->() eq 'C');

print 'TOTAL_FAILs=', scalar(@fails), "\n";
