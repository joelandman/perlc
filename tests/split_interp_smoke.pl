# split /PATTERN/ interpolates variables like =~ does; it used to pass the
# raw text ("$sep") to the regex engine. @_ outside a sub is the empty
# @main::_, not (0).
my $sep = ",";
my @a = split /$sep/, "a,b,c";
print scalar(@a), ": @a\n";
my @seps = (":", ";");
my @b = split /$seps[1]/, "x;y;z";
print scalar(@b), ": @b\n";
sub count { scalar(@_) }
print "file-scope \@_: ", count(@_), " ", &count, "\n";
