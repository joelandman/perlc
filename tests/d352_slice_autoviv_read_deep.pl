# D352 deep: read-direction slice autovivification beyond the smoke shapes —
# three-level chains, the foreach/map/grep iteration contexts (a slice read
# through any of them autovivifies too), named-hash and named-array element
# bases, the scalar-context form, the @$r{keys} sigil-chain form (the base is
# the variable itself — no side effect on it), writing into a base the read
# autovivified (the D346b one-level write shape, which must keep working and
# must see the autovivified container), and — case 10 — a slice through a
# DEFINED NON-REF base, which must autovivify nothing AND destroy nothing
# (perl dies on that shape; perlc stays lenient without clobbering the value).
# The 2-level slice WRITE remains a separate open divergence and is
# deliberately not exercised.
#
# No undef value is ever stringified; defined/exists checks are used instead.
use strict;
use warnings;

# 1. three-level chain: every level autovivifies
my $z = {};
my @v = @{$z->{p}{q}{r}}{qw(k)};
print "1a vals: ", join(",", map { defined $_ ? $_ : "U" } @v), "\n";
print "1b chain: ", (exists $z->{p} ? "y" : "n"), (exists $z->{p}{q} ? "y" : "n"),
      (exists $z->{p}{q}{r} ? "y" : "n"), "\n";

# 2. iteration contexts all autovivify the base
my $o1 = {};
my @seen;
foreach my $x (@{$o1->{f}}{qw(a b)}) { push @seen, defined $x ? $x : "U"; }
print "2a seen: @seen exists o1->{f}: ", (exists $o1->{f} ? "yes" : "no"), "\n";

my $o2 = {};
my @m = map { defined $_ ? $_ : "U" } @{$o2->{g}}{qw(k1)};
print "2b m: @m exists o2->{g}: ", (exists $o2->{g} ? "yes" : "no"), "\n";

my $o3 = {};
my @gr = grep { defined } @{$o3->{h}}{qw(n1 n2)};
print "2c g n=", scalar(@gr), " exists o3->{h}: ", (exists $o3->{h} ? "yes" : "no"), "\n";

# 3. named-hash element base
my %hh = ();
my @w = @{$hh{k}}{qw(a b)};
print "3a vals: ", join(",", map { defined $_ ? $_ : "U" } @w),
      " exists hh{k}: ", (exists $hh{k} ? "yes" : "no"), "\n";

# 4. named-array element base (undef element becomes a HASH for a hash slice)
my @aa = ();
my @x = @{$aa[0]}{qw(k2)};
print "4a vals: ", join(",", map { defined $_ ? $_ : "U" } @x),
      " ref aa[0]: ", (ref($aa[0]) || "none"), "\n";

# 5. scalar context: the base still autovivifies (the slice's scalar value
#    itself is not printed — it is undef and would warn)
my $o5 = {};
my $n = @{$o5->{s}}{qw(a b c)};
print "5 exists o5->{s}: ", (exists $o5->{s} ? "yes" : "no"), "\n";

# 6. sigil-chain form: @$r{keys} — the base IS the variable, so no side
#    effect on $r itself; values (and the missing key) read as usual
my $r6 = {p => 1};
my @s6 = @$r6{qw(p q)};
print "6a vals: ", join(",", map { defined $_ ? $_ : "U" } @s6), "\n";
print "6b ref r6: ", (ref($r6) || "none"), "\n";

# 7. write into a one-level base the READ autovivified, then read it back
my $u = {};
my @probe = @{$u->{st}}{qw(m)};          # read autovivifies $u->{st}
print "7a exists u->{st}: ", (exists $u->{st} ? "yes" : "no"), "\n";
@{$u->{st}}{qw(m n)} = (10, 20);         # D346b write shape on it
my @back = @{$u->{st}}{qw(m n)};
print "7b vals: ", join(",", @back), "\n";

# 8. values written into an autovivified base are readable individually
my $v8 = {};
my @r8 = @{$v8->{cfg}}{qw(mode)};        # autovivify only
$v8->{cfg}{mode} = "fast";
print "8 mode: ", $v8->{cfg}{mode}, "\n";

# 9. an existing hash-ref base is filled in place by a later write (same
#    container — the D346b same-container contract, from the read side)
my $c9 = {};
$c9->{box} = {};
my $before = $c9->{box};
my @b9 = @{$c9->{box}}{qw(x)};           # read over the existing base
$c9->{box}{x} = 1;
print "9 same-container: ", ($before == $c9->{box} ? "yes" : "no"),
      " x: ", $c9->{box}{x}, "\n";

# 10. a slice through a DEFINED NON-REF base must not destroy the value.
#     Real perl DIES here ("Not a HASH reference" — caught by the eval); perlc
#     is lenient (no die), but the read-only walker (perl_cell_autoviv_*) hands
#     back a throwaway container instead of replacing the value the way the
#     write-path autoviv helpers would.  Only the base's survival is observed:
#     the slice result itself diverges (perl's eval yields (), perlc's an empty
#     list) and that leniency is pre-existing, so @nv/@av2/@nu are never read.
my %nb = (x => "abc");
my @nv  = eval { @{$nb{x}}{qw(k)} };
print "10a nb{x}=", $nb{x}, " ref=", (ref($nb{x}) || "scalar"), "\n";
my %na = (y => "str");
my @av2 = eval { @{$na{y}}[0] };
print "10b na{y}=", $na{y}, " ref=", (ref($na{y}) || "scalar"), "\n";
my %nn = (z => 42);
my @nu  = eval { @{$nn{z}}{qw(q)} };
print "10c nn{z}=", $nn{z}, "\n";