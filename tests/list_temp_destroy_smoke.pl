# Objects that pass through a list temporary reach DESTROY like in perl.
package N;
sub new { my ($c, $id) = @_; return bless { id => $id }, $c }
sub id { $_[0]{id} }
sub DESTROY { print "DESTROY $_[0]{id}\n" }
package main;
my @o = map { N->new("m$_") } 1 .. 2;
@o = ();
print "after map\n";
push @o, N->new("p");
@o = ();
print "after push\n";
sub f { return $_[0]->id }
print "f=", f(N->new("t")), "\n";
print "done\n";
