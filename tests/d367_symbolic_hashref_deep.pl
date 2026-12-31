# D367 deep: symbolic hash references — \%$scalar / \%{EXPR}, B.pm's
# "*main::Foo" typeglob-marker form, package resolution (a bare name resolves
# in the CURRENT package, a '::'-name is absolute), and the named-\%h
# regression. Symbolic refs never see `my` lexicals (perl fundamental), so
# these resolve through the package globs.
no strict 'refs';
%main::Foo = (a=>1, b=>2);
%main::Bar = (c=>3);
our %named = (n=>1);
sub show { my $r = $_[0]; return join(",", sort keys %$r); }

# named regression
print "named=[", show(\%named), "]\n";
# B.pm form: a leading '*' (typeglob marker) is stripped
my $fullname = "*main::Foo";
print "star=[", show(\%$fullname), "]\n";
# qualified name, assignment context
my $q = "main::Bar";
my $r2 = \%$q;
print "assign=[", join(",", sort keys %$r2), "]\n";
# brace form with an interpolated qualified name
my $type = "main";
print "brace=[", show(\%{"${type}::Foo"}), "]\n";
# bare name -> current package (main) -> %main::Foo
my $bare = "Foo";
print "bare=[", show(\%$bare), "]\n";

# a bare name inside a non-main package resolves in THAT package
package Sub;
no strict 'refs';
%Sub::Local = (x=>9, y=>8);
our $ln = "Local";
sub showsub { my $r = $_[0]; return join(",", sort keys %$r); }
print "inpkg-bare=[", showsub(\%$ln), "]\n";   # %Sub::Local -> x,y
package main;