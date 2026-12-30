use strict; use warnings;
# D361 smoke: the % of a parenless bareword call's hash-deref argument
# (f %{$h}) must lex as a HASH sigil, not a modulus operator. Before the fix
# the call was never built: the bareword auto-quoted and %{$h} became a
# modulo, so the Autom4te/Channels.pm `_merge_options %{$channels{$name}},
# %opts` shape died "Argument ... isn't numeric in modulus".
sub g { my @a = @_; return scalar(@a); }
my $h = { a => 1, b => 2, c => 3 };
my $n1 = g %{$h};     # parenless, no space
my $n2 = g %{ $h };   # parenless, with space
print "$n1 $n2\n";