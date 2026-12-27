# D345: Mojo::Util::_stash — the stash accessor every Mojolicious
# controller/app delegates to. Real body (Mojo/Util.pm):
#
#   my ($name, $object) = (shift, shift);
#   return $object->{$name} //= {} unless @_;          # hash
#   return $object->{$name}{$_[0]} unless @_ > 1 || ref $_[0];   # get
#   my $values = ref $_[0] ? $_[0] : {@_};             # set
#   @{$object->{$name}}{keys %$values} = values %$values;
#   return $object;                                    # set returns $object
#
# perlc implements it natively. The SET path's return is the invocant
# clone (D345: codegen clones it before freeing the argument array, or
# the sub-return epilogue clones freed memory). Odd-tail set lists warn
# in real perl only — not exercised here.
use strict; use warnings;
use Scalar::Util qw(blessed);
use Mojo::Util;

my $obj = {};

# hash path: no rest args -> a hash ref, created on first use
my $h = Mojo::Util::_stash("flash", $obj);
print "1 reftype=[", ref($h), "]\n";
print "2 same-container=", ($h == $obj->{flash} ? "y" : "n"), "\n";

# get path: one non-ref rest arg -> the key's value
Mojo::Util::_stash("flash", $obj, msg => "hi");
print "3 get=[", Mojo::Util::_stash("flash", $obj, "msg"), "]\n";

# set path with a list: returns the invocant
my $ret = Mojo::Util::_stash("flash", $obj, k2 => "v2");
print "4 set-ret-identity=", ($ret == $obj ? "same" : "diff"), "\n";
print "5 set-ret-reftype=[", ref($ret), "]\n";

# set path with a hashref
my $ret2 = Mojo::Util::_stash("flash", $obj, { k3 => "v3" });
print "6 hashret-identity=", ($ret2 == $obj ? "same" : "diff"), "\n";
print "7 k3=[", Mojo::Util::_stash("flash", $obj, "k3"), "]\n";

# a blessed invocant: the return keeps its class (the D345 dangling-clone
# shape — a garbage blessed_class made `->app` die)
package D345Obj;
sub new  { my $c = shift; return bless { stash => {} }, $c }
sub stash { Mojo::Util::_stash(stash => @_) }
sub app  { return "APP-OK" }
package main;
my $o = D345Obj->new;
my $r = $o->stash("mojo.rendered" => 1);
print "8 blessed=", (blessed($r) // "NO"), "\n";
print "9 chain=", (eval { $r->app } // "DIED"), "\n";
my $r2 = $o->stash;
print "10 get-reftype=[", ref($r2), "] rendered=", ($r2->{"mojo.rendered"} // "U"), "\n";

# nested stash through the hash path
my $nest = Mojo::Util::_stash("outer", Mojo::Util::_stash("inner", $obj));
print "11 nested-reftype=[", ref($nest), "]\n";