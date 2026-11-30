# Scalar tie: FETCH on read, STORE on write, untie, tied.
package Upper;
sub TIESCALAR { my ($c, $v) = @_; return bless { v => $v }, $c }
sub FETCH { my $s = shift; print "FETCH\n"; return uc $s->{v} }
sub STORE { my ($s, $v) = @_; print "STORE($v)\n"; $s->{v} = $v }
package main;
my $x;
tie $x, 'Upper', 'abc';
print "x=$x\n";
$x = 'hello';
print "now=$x\n";
print "tied=", ref(tied $x), "\n";
untie $x;
print "untied=$x tied=", (tied $x ? 1 : 0), "\n";
