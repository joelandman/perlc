# A closure does not capture a lexical that it names only inside an eval
# string (D290): once the declaring scope has exited, the eval sees undef.
# While the scope is still running, the eval sees the live value.
my $late = do { my $x = "kept?"; sub { my $r = eval '$x'; defined $r ? $r : "undef" } };
print "after scope: ", $late->(), "\n";
sub now { my $y = "live"; my $c = sub { eval '$y' }; $c->() }
print "during scope: ", now(), "\n";
my $named = do { my $z = "named"; sub { my $t = $z; eval '$z' } };
print "named in body: ", $named->(), "\n";
