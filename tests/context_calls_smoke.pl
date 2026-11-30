# \&$name, &$name(), scalar(f()) in a list, and reverse in scalar context.
sub r { return (1, 2, 3) }
my $n = "r";
my $c = \&$n;
my @l = $c->();
print "coderef=@l\n";
my @m = &$n();
print "ampcall=@m\n";
sub ctx { return wantarray ? "list" : "scalar" }
my %h = (k => scalar(ctx()));
print "scalar_in_list=$h{k}\n";
my @g = (3, 1, 2);
sub rv { return reverse @g }
my $s = rv();
print "reverse=$s\n";
