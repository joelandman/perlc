# D299: element read-modify-write on `: shared` arrays and hashes, named
# and through references, single-threaded values vs perl, locked
# multi-threaded totals, and unlocked RMW racing delete/clear (survival).
use threads;
use threads::shared;
my %h : shared;
my @a : shared;
sub show { join ",", map { defined $_ ? $_ : "u" } @_ }

# post/pre increment and decrement values
my @v;
push @v, $h{p}++; push @v, $h{p}++; push @v, ++$h{p}; push @v, $h{p}--; push @v, --$h{p};
push @v, $a[0]++; push @v, ++$a[0]; push @v, $a[0]--; push @v, --$a[0];
my $old = $h{q}--;  push @v, $old;   # post-decrement of undef is undef
print "1: ", show(@v), " h=$h{p} a=$a[0]\n";

# magic string increment
$h{str} = "az";  $h{str}++;
$a[1]  = "Zz";   $a[1]++;
$h{num} = "9";   $h{num}++;
print "2: $h{str} $a[1] $h{num}\n";

# op= forms
$h{x} = 10;
$h{x} += 3; $h{x} -= 1; $h{x} *= 4; $h{x} /= 2; $h{x} **= 2; $h{x} %= 7;
$h{c} = "a"; $h{c} .= "b" for 1 .. 3; $h{c} x= 2;
$h{b} = 6; $h{b} |= 1; $h{b} &= 5; $h{b} ^= 3; $h{b} <<= 2; $h{b} >>= 1;
print "3: x=$h{x} c=$h{c} b=$h{b}\n";

# ||= &&= //= : stores only when needed; key creation as in perl
$h{t1} = 0;  $h{t1} ||= "set";
$h{t2} = 5;  $h{t2} ||= "no";
$h{t3} = 5;  $h{t3} &&= "and";
$h{t4} = 0;  $h{t4} &&= "no";
$h{t5} //= "dflt";
$h{t6} = 0;  $h{t6} //= "no";
print "4: ", join(" ", map { "$_=$h{$_}" } qw(t1 t2 t3 t4 t5 t6)), "\n";
print "4: exists t7=", (exists $h{t7} ? 1 : 0), "\n";
my $r7 = ($h{t7} ||= 0);
print "4: after ||= 0 exists t7=", (exists $h{t7} ? 1 : 0), " r=$r7\n";

# negative and extending indices
@a = (1, 2, 3);
$a[-1] += 10; $a[-3]++; $a[5] .= "e"; $a[4] //= "f";
print "5: ", show(@a), " len=", scalar(@a), "\n";
my $died = eval { $a[-20]++; 1 } ? "no" : "yes";
print "5: died=$died\n";

# through references, including shared_clone
my $hr = \%h;
my $ar = \@a;
$hr->{via}++; $hr->{via} += 2; $ar->[0] *= 3; $ar->[1]++;
my $sc = shared_clone({ n => 1, list => [1, 2] });
$sc->{n}++; $sc->{n} .= "!"; $sc->{list}[1] += 40; $sc->{list}[0]--;
print "6: via=$h{via} a0=$a[0] a1=$a[1] sc=$sc->{n} list=", show(@{ $sc->{list} }), "\n";

# the value of the expression itself
my $e1 = ($h{e} += 5);
my $e2 = ($h{e} .= "z");
my $e3 = ($h{nn} //= 4) + 1;
print "7: $e1 $e2 $e3\n";

# a variable key and an element key
my $k = "dyn";
$h{$k}++; $h{"$k$k"} += 2; $h{ $a[2] }++;
print "8: ", join(" ", map { "$_=$h{$_}" } grep { /dyn|^3$/ } sort keys %h), "\n";

# locked increments from several threads give exact totals
my %cnt : shared;
my @slot : shared;
my @t = map {
    threads->create(sub {
        for my $i (1 .. 5000) {
            { lock(%cnt); $cnt{total}++; $cnt{ "m" . ($i % 3) } += 2; }
            { lock(@slot); $slot[$i % 4]++; }
        }
        return 1;
    });
} 1 .. 4;
$_->join for @t;
print "9: total=$cnt{total} m0=$cnt{m0} m1=$cnt{m1} m2=$cnt{m2} slots=", show(@slot), "\n";

# unlocked RMW racing delete/clear: survives (values are racy, as in perl)
my %race : shared;
my @race : shared;
my @r = map {
    my $w = $_;
    threads->create(sub {
        for my $i (1 .. 30000) {
            if ($w % 3 == 0) { delete $race{k}; delete $race{s}; delete $race[1]; %race = () if $i % 1000 == 0 }
            elsif ($w % 3 == 1) { $race{k}++; $race{s} .= "abc"; $race{s} = "" if length($race{s} // "") > 60; $race[1] += 2 }
            else { $race{k} ||= 1; $race{k} //= 2; --$race{k}; $race[1]-- }
        }
        return 1;
    });
} 1 .. 6;
my $done = 0;
$done += $_->join for @r;
print "10: raced threads finished: $done\n";
