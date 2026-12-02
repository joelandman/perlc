# Global destruction (D290): a self-referencing object never reaches a zero
# refcount, so its DESTROY runs only at program exit (after END).
use strict;
use warnings;
package Node;
sub new { my ($c, $n) = @_; my $s = bless { n => $n }, $c; $s->{me} = $s; $s }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
END { print "END\n" }
{ my $loop = Node->new("cycle"); }
print "after block\n";
