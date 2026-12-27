# D333 deep: the "${EXPR}" deref surface — array elements that ARE scalar
# refs, a method call returning a scalar ref (the deref form requires the
# expression to yield a SCALAR ref), and the simple-name forms that must
# NOT deref. Also the code-form ${ ... } (outside strings) and the
# $$r-vs-${name} distinction.
use strict; use warnings;

my $aref = [ \"first", \"second" ];   # array OF scalar refs
my $h    = { k => \"deepval" };       # hash value is a scalar ref

package D333Obj;
sub new  { my $c = shift; return bless { v => "methval" }, $c }
sub vref { my $self = shift; return \$self->{v} }
package main;
my $obj = D333Obj->new;

# expression forms: evaluated, then derefed as a SCALAR ref
print "1 elem=[${ $aref->[0] }]\n";
print "2 meth=[${ $obj->vref }]\n";
print "3 hashval=[${ $h->{k} }]\n";

# simple-name forms: the braces are pure disambiguation (a string value
# here would DIE if the braces derefed)
my $x = 7;
print "4 simple=[${x}]\n";
print "5 plain=[${x}y]\n";

# code form: ${ ... } is the same variable
my $code = ${ $aref->[1] };
print "6 codeform=[$code]\n";

# $$r derefs; ${ref} (bare name) does not — it stringifies the ref itself,
# so compare via the code form instead of printing an address
my $ref = \$x;
print "7 dref=[$$ref] code-brace=[${$ref}]\n";

# an expression that is itself a brace-deref chain
my $href = { inner => \ "inval" };
print "8 chain=[${ $href->{inner} }]\n";