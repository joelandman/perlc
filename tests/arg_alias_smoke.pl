# @_ aliases the caller's variables and elements (D292): writing $_[N]
# changes the argument. A missing hash/array element is created only if
# the sub writes it.
use strict;
use warnings;
sub inc { $_[0]++ }
sub put { $_[0] = "set" }
my $x = 1;          inc($x);       print "scalar: $x\n";
my @a = (1, 2, 3);  inc($a[1]);    print "array elem: @a\n";
my %h = (k => 5);   inc($h{k});    print "hash elem: $h{k}\n";
my $r = [7];        inc($r->[0]);  print "arrayref elem: $r->[0]\n";
my $hr = {q => 1};  inc($hr->{q}); print "hashref elem: $hr->{q}\n";
put($h{new});  print "written missing key: ", (exists $h{new} ? $h{new} : "absent"), "\n";
sub look { my $v = $_[0]; return defined $v ? $v : "undef" }
look($h{ghost}); print "read missing key: ", (exists $h{ghost} ? "created" : "absent"), "\n";
