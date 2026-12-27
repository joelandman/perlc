# D326 deep: weaken/refaddr on every ref type, the qualified
# Scalar::Util:: forms, weaken inside a method (`weaken $self`, the Mojo
# Server::Daemon shape), and refaddr stability across calls.
use strict; use warnings;
use Scalar::Util qw(weaken refaddr blessed);

# arrays and code refs
my @arr = (1, 2, 3);
my $aref = \@arr;
my $astrong = $aref;
weaken $aref;
print "1 array-alive=[", ref($aref), "]\n";
print "2 array-addr=", (refaddr($aref) == refaddr($astrong) ? "stable" : "moved"), "\n";

my $code = sub { 42 };
my $cstrong = $code;
weaken $code;
print "3 coderef-alive=[", ref($code), "] calls=", $code->(), "\n";

# scalar refs
my $sv = "hello";
my $sref = \$sv;
my $svstrong = $sref;
weaken $sref;
print "4 scalarref-alive=[", ref($sref), "] val=", $$sref, "\n";

# blessed refs keep their class after weaken
my $obj = bless { k => 1 }, "D326Pkg";
my $ostrong = $obj;
weaken $obj;
print "5 blessed=[", (blessed($obj) // "NO"), "] ref=[", ref($obj), "]\n";

# qualified forms
my $q = { q => 1 };
my $qstrong = $q;
Scalar::Util::weaken($q);
print "6 qual-weaken=[", ref($q), "] qual-refaddr=", (refaddr($q) == refaddr($qstrong) ? "stable" : "moved"), "\n";

# weaken $self inside a method (the Daemon.pm shape)
package D326M;
sub new { my $c = shift; return bless { self => $_[0] }, $c }
sub weaken_self { my $s = shift; Scalar::Util::weaken($s); return ref($s) }
package main;
my $m = D326M->new("payload");
print "7 method-weaken=[", $m->weaken_self, "]\n";

# refaddr of a non-ref is undef; of the same referent via two refs is equal
print "8 refaddr-scalar=", (defined refaddr("str") ? "n" : "y"), "\n";
my $h = { x => 1 };
my $h2 = $h;
print "9 same-referent=", (refaddr($h) == refaddr($h2) ? "y" : "n"), "\n";