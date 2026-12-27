# D345 deep: _stash through the full delegation chain — app-level stash
# (a hash ref in the invocant), repeated set/get cycles, the hash path
# on an existing key (no re-create), a get of a missing key (undef), and
# set-overwrite of an existing key. No odd-tail set lists (real perl
# warns on those; perlc does not — the harness merges stderr).
use strict; use warnings;
use Mojo::Util;

package D345App;
sub new  { my $c = shift; return bless { stash => {} }, $c }
sub stash { Mojo::Util::_stash(stash => @_) }
package main;

my $app = D345App->new;

# set then get, repeatedly
$app->stash(user => "joe");
$app->stash(role => "admin");
print "1 user=[", $app->stash("user"), "]\n";
print "2 role=[", $app->stash("role"), "]\n";

# overwrite
$app->stash(user => "jane");
print "3 overwritten=[", $app->stash("user"), "]\n";

# missing key -> undef
print "4 missing=", (defined $app->stash("nope") ? "defined" : "undef"), "\n";

# hash path returns the SAME stash hash every time
my $s1 = $app->stash;
my $s2 = $app->stash;
print "5 same-stash=", ($s1 == $s2 ? "same" : "diff"), "\n";
print "6 stash-keys=", scalar(keys %$s1), "\n";

# set with a hashref merges into the existing stash
$app->stash({ a => 1, b => 2 });
print "7 merged-a=", $app->stash("a"), " b=", $app->stash("b"), "\n";
print "8 user-survives=", $app->stash("user"), "\n";

# the set path returns the app itself (chainable)
my $ret = $app->stash(chain => 1);
print "9 chainable=", (ref($ret) eq "D345App" ? "y" : "n"), "\n";
print "10 chain-val=", $app->stash("chain"), "\n";