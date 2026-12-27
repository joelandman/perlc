# D322 deep: the app's exact bootstrap pattern (Mojo::DynamicMethods::register
# — `state %dyn_methods; state $setup = do { fieldhash %dyn_methods; 1 };`
# then nested-hash stores), plus repeat calls and a pre-populated hash.
# Ordinary hash behavior must be identical under real perl (XS weak keys)
# and perlc (native no-op). fieldhash's RETURN value is not observable in
# ordinary use (the app discards it), so it is not tested. The state hash is
# only reachable through register (as in the app, where it is handed to
# BUILD_DYNAMIC as \%dyn_methods).
use strict; use warnings;
use feature 'state';
use Hash::Util::FieldHash qw(fieldhash);

sub register {
    my ($op, $object, $name, $code) = @_;
    state %dyn_methods;
    state $setup = do { fieldhash %dyn_methods; 1 };
    return "setup=$setup" if $op eq 'setup';
    if ($op eq 'store')  { $dyn_methods{$object}{$name} = $code; return "stored"; }
    if ($op eq 'lookup') {
        my $fn = $dyn_methods{$object} ? $dyn_methods{$object}{$name} : undef;
        return $fn ? $fn->() : "none";
    }
    if ($op eq 'exists') { return exists $dyn_methods{$object} ? 1 : 0; }
    if ($op eq 'keys')   { return join(",", sort keys %dyn_methods); }
    return "?";
}

print register('setup'), "\n";
print register('store', "obj1", "can",  sub { "yes" }),   "\n";
print register('store', "obj2", "foo",  sub { "bar" }),   "\n";
print register('store', "obj1", "walk", sub { "moved" }), "\n";
print "obj1-can=",  register('lookup', "obj1", "can"),  "\n";
print "obj2-foo=",  register('lookup', "obj2", "foo"),  "\n";
print "obj1-walk=", register('lookup', "obj1", "walk"), "\n";
print "obj2-missing=", register('lookup', "obj2", "can"), "\n";
print "exists-obj1=", register('exists', "obj1"), "\n";
print "exists-obj3=", register('exists', "obj3"), "\n";
print "keys=", register('keys'), "\n";

# repeat call on an already-fieldhashed hash, and on a pre-populated one
my %pre = (x => 1, y => 2);
fieldhash %pre;
fieldhash %pre;
$pre{z} = 3;
print "pre=", join(",", sort keys %pre), "\n";

# inside a loop / conditional (the sigil fix interacts with both)
my %acc;
fieldhash %acc;
for my $k (qw(a b c)) { $acc{$k} .= uc($k); }
print "acc=", join(",", map { "$_=$acc{$_}" } sort keys %acc), "\n";