# A method call must not keep its invocant alive: undef reaches DESTROY.
package Obj;
sub new { my ($c, $n) = @_; return bless { n => $n }, $c }
sub name { my $s = shift; return $s->{n} }
sub DESTROY { my $s = shift; print "DESTROY $s->{n}\n" }
package main;
my $o = Obj->new("a");
print "name=", $o->name, "\n";
undef $o;
print "after undef\n";
my $cb = sub { return $_[0]->name };
my $p = Obj->new("b");
print "cb=", $cb->($p), "\n";
undef $p;
print "done\n";
