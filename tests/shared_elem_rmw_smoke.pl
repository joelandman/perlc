# Read-modify-write on elements of `: shared` containers (D299): ++/--,
# op=, ||=, //= give perl's values, and an unlocked increment racing a
# delete of the same key no longer touches a freed cell.
use threads;
use threads::shared;
my %h : shared;
my @a : shared;
$h{n}++;
$h{n} += 5;
$h{s} .= "ab";
$h{s} .= "cd";
$h{d} //= 7;
$h{d} ||= 9;
$a[2]++;
$a[-1] *= 10;
print join(",", map { "$_=$h{$_}" } sort keys %h), "\n";
print join(",", map { defined $_ ? $_ : "u" } @a), "\n";
my @t = map {
    my $w = $_;
    threads->create(sub {
        for (1 .. 20000) {
            if ($w % 2) { $h{k}++; $h{t} .= "x"; $h{t} = "" if length $h{t} > 40 }
            else { delete $h{k}; delete $h{t} }
        }
        return 1;
    });
} 1 .. 4;
my $ok = 0;
$ok += $_->join for @t;
print "threads finished: $ok\n";
