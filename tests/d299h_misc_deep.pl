# D299h: the smaller fixes, deeper.
use strict;
use warnings;
my %h; my $r; my @l; my $o = {};
%{$h{p}} = map { +"$_" => 1 } grep { !m,/, } ("a", "b/c", "d");
%$r = (z => 1);
%{$l[2]} = (q => 9);
%{$o->{in}} = (w => 5);
@{$h{arr}} = (1, 2, 3);
print "1: ", join(",", sort keys %{$h{p}}), " ", join(",", keys %$r), " $l[2]{q} $o->{in}{w} @{$h{arr}}\n";
print "2: ", join(",", sort keys %{{map { $_ => 1 } qw(m n)}}), " ", join(",", sort values %{{a => 1, b => 2}}), "\n";
package L;
sub new { bless { List => { a => 1, b => 2 } }, shift }
sub list { keys %{ $_[0]{List} } }
sub list2 { return keys %{ $_[0]{List} } }
sub vals { values %{ $_[0]{List} } }
sub count { scalar keys %{ $_[0]{List} } }
package main;
my $obj = L->new;
my @x = $obj->list;
my $n = $obj->list;
print "3: ", scalar(@x), " $n ", join(",", sort $obj->list2), " ", join(",", sort { $a <=> $b } $obj->vals),
      " ", $obj->count, "\n";
for my $k (sort $obj->list) { print "4: $k\n" }
my $name = "/etc/hostname";
open(NEWHASH, "md5sum $name |") || die "Could not run md5sum: $!";
while (<NEWHASH>) { chomp; my ($hash) = /^(\S+)/; print "5: ", length($hash), "\n" }
close NEWHASH;
my @cmd = ("printf", "%s-%s\n", "a", "b");
open(my $h1, "-|", @cmd) or die; print "6: ", <$h1>; close $h1;
open(OUT, "| tr a-z A-Z") or die; print OUT "7: upper me\n"; close OUT;
open(my $w, "|-", "cat") or die; print $w "8: to cat\n"; close $w;
open(F, "false |") or die; my @lines = <F>; close F; print "9: ", $? >> 8, "\n";
our $N;
($N = "a/b/c") =~ s|.*/||;
my $q; ($q = "Hello") =~ tr/a-z/A-Z/;
my $cnt = (my $d = "xyz") =~ s/y/Y/;
(my $t = "aaa") =~ tr/a/b/;
print "10: $N $q $cnt $d $t\n";
print "11: ", ($main::0 eq $0 ? "same" : "differ"), " $?\n";
