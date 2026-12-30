use strict; use warnings;
# D361 deep: a parenless bareword call carrying a hash-deref argument. The %
# of `%{` must lex as a HASH sigil (a deref flattened into the call), never a
# modulus operator. Real shape: Autom4te/Channels.pm `_merge_options
# %{$channels{$name}}, %opts` against `sub _merge_options (\%%)`.
#
# Scope note: `%$` (e.g. `f %$hr`) is the same class of deref but is
# deliberately NOT fixed here — `$v` is a valid modulo operand, so routing
# `%$` to a hash sigil would regress `CONST % $v` (a real modulo). Only `%{`
# is unambiguous (`{` can never be a modulo operand).
use constant PI => 3;

# --- the fix: parenless deref calls flatten the hash into the call ---
sub g { my @a = @_; return scalar(@a); }
my $h = { a => 1, b => 2, c => 3 };
my $n1 = g %{$h};
my $n2 = g %{ $h };
print "flat: $n1 $n2\n";

# --- prototype forms, still parenless ---
sub pref (\%) { my ($r, @rest) = @_; return ref($r) . ":" . scalar(@rest); }
my $pr = pref %{$h};
print "pref: $pr\n";
sub pslap (%) { my %hh = @_; return scalar(keys %hh); }
my $ps = pslap %{$h};
print "pslap: $ps\n";

# --- the Channels.pm two-hash shape (\%%): a deref hashref + a slurped hash ---
our %channels;
$channels{foo} = { a => 1, b => 2 };
sub merge (\%%) {
    my ($hash, %opts) = @_;
    for my $k (keys %opts) { $hash->{$k} = $opts{$k} if exists $hash->{$k}; }
    return join(",", map {"$_=$hash->{$_}"} sort keys %$hash);
}
my %opts = ( a => 99 );
my $m = merge %{$channels{foo}}, %opts;
print "channels: $m\n";

# --- regression: modulo is unaffected (only `%{` is routed to a hash sigil) ---
my $x = 17; my $y = 5;
my $mp = $x % $y;
my $mn = -7 % 3;
my $mc = PI % $y;
print "mod: $mp $mn $mc\n";

# --- regression: D321 identifier form and the parenthesized form ---
my %hh = (p=>1, q=>2);
my $idi = g %hh;
my $par = g(%{$h});
print "regress: $idi $par\n";

# --- regression: a standalone hash deref still works ---
my @k = sort keys %{$h};
print "standalone: @k\n";