# Lexical containers are freed at scope exit even when a named sub
# elsewhere uses a same-named global, when an element was localized, or
# when the array went through a \@ prototype (D294). DESTROY shows when.
use strict;
use warnings;
package Obj;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "DESTROY $_[0]{n}\n" }
package main;
our @list;
sub helper { push @list, 1 }
sub other { my @list = (Obj->new("other's lexical")); return scalar @list }
other(); print "after other\n";
sub loc { my @a = (Obj->new("localized array")); local $a[0] = 5; return 1 }
loc(); print "after loc\n";
sub count(\@) { scalar @{ $_[0] } }
sub proto { my @a = (Obj->new("proto arg")); return count(@a) }
proto(); print "after proto\n";
