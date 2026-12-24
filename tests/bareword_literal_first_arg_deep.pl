# Deep test for the literal-first-arg bareword-call fix.
#
# Mojolicious route verbs (get/post/put/...) are created at runtime via
# monkey_patch, so perlc must DEFER the "is this sub defined?" check to
# runtime and emit the literal-first-arg call (e.g. `get '/x' => sub{}`)
# rather than a "String found where operator expected / predeclare"
# compile error. Before the fix this was a hard compile error in perlc.
# Every shape below must match real Perl byte-for-byte.

my @results;
sub check { my ($n, $ok) = @_; push @results, $ok ? "ok:$n" : "FAIL:$n"; }

sub get { my ($p, $cb) = @_; return "r:$p:" . $cb->(); }
sub tag { my ($n) = @_; return "tagged:$n"; }
sub pairs { return ('k1', 'v1', 'k2', 'v2'); }

# 1. fat-arrow form (canonical Mojolicious idiom) assigned then compared
my $r1 = get '/a' => sub { 1 };
check('fatarrow_assigned', $r1 eq "r:/a:1");

# 2. literal int / float first args
check('int',  tag 42 eq "tagged:42");
check('float', tag 2.5 eq "tagged:2.5");

# 3. literal-first-arg inside a ternary (scalar context repeats the sub)
check('ternary', (tag 7 ? tag 7 : 'none') eq "tagged:tagged:7");

# 4. literal-first-arg in list context (first arg ignored, list returned)
my @got = pairs 'ignored';
check('listctx', join(",", @got) eq "k1,v1,k2,v2");

# 5. literal-first-arg assigned to a variable
my $r = get '/z' => sub { 9 };
check('assign', $r eq "r:/z:9");

# 6. package-qualified literal-first-arg
package Foo;
sub bar { my ($s) = @_; return "Bar:$s"; }
package main;
check('qualified', Foo::bar 'q' eq "Bar:q");

# 7. another package-qualified literal-first-arg
package Baz;
sub qux { my ($s) = @_; return "Qux:$s"; }
package main;
check('qualified2', Baz::qux 99 eq "Qux:99");

# 8. the exact shape that used to be a hard compile error: a literal
#    first arg where the name merely LOOKS like an operator
my $r3 = get '/deep' => sub { 2 };
check('lookslike', $r3 eq "r:/deep:2");

# 9. literal-first-arg with a bare string arg (no fat arrow)
check('barestr', tag 'hi' eq "tagged:hi");

print join("\n", @results), "\n";
