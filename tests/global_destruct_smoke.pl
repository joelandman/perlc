# Global destruction (D290): objects still referenced when the program ends
# get DESTROY: main-program lexicals first (reverse declaration order), then
# whatever is left (here one package variable).
use strict;
use warnings;
package Obj;
sub new { my ($c, $n) = @_; bless { n => $n }, $c }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
my $first = Obj->new("first");
my $second = Obj->new("second");
our $global = Obj->new("global");
{ my $t = Obj->new("scoped"); }
print "end of main\n";
