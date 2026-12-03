# D299: named subs nested in a sub body, first-instance binding, vs perl.
no warnings;
sub show { defined $_[0] ? $_[0] : "u" }

# called before the outer sub ever ran: the variables are undef / empty
sub outer1 {
    my $x = shift;
    my @arr = ($x) x 3;
    my %hash = (v => $x);
    sub inner1 { return show($x) . " " . scalar(@arr) . " " . show($hash{v}) }
    return inner1();
}
print "1: ", inner1(), "\n";
print "1: ", outer1(7), " | ", inner1(), "\n";
print "1: ", outer1(8), " | ", inner1(), "\n";

# list-form my, and the nested sub writes the variable
sub setup {
    my ($name, $count) = @_;
    sub describe { $count++; return "$name:$count" }
    return describe();
}
print "2: ", setup("a", 1), " ", setup("b", 10), " ", describe(), "\n";

# nested deeper: a block inside the sub body, and two levels of subs
sub level1 {
    my $outer = "o";
    if (1) {
        my $mid = "m";
        sub level2 {
            my $own = "w";
            sub level3 { return show($outer) . show($mid) . show($own) }
            return level3();
        }
    }
    return level2();
}
print "3: ", level3(), " ", level1(), " ", level3(), "\n";

# the outer sub called many times: later instances are independent
sub accum {
    my @seen;
    push @seen, @_;
    sub seen { return join(",", @seen) }
    return scalar(@seen);
}
my @counts = map { accum($_, $_ * 10) } 1 .. 4;
print "4: @counts | ", seen(), "\n";

# a hash the nested sub fills and the outer sub reads
sub registry {
    my %reg;
    sub register { $reg{$_[0]} = $_[1]; return scalar(keys %reg) }
    register("first", 1);
    return join(",", map { "$_=$reg{$_}" } sort keys %reg);
}
print "5: ", registry(), " | ", registry(), " | ", register("late", 9), "\n";

# a nested sub that only declares a same-named lexical of its own is
# independent of the outer variable
sub shadow {
    my $v = "outer";
    sub own_v { my $v = "inner"; return $v }
    return $v . "/" . own_v();
}
print "6: ", shadow(), " ", own_v(), "\n";

# methods: a package sub nested in another package sub
package Widget;
sub make {
    my $class = shift;
    my $made = 0;
    sub made_count { return $made }
    $made++;
    return bless { id => $made }, $class;
}
package main;
my $w1 = Widget->make; my $w2 = Widget->make;
print "7: ", $w1->{id}, " ", $w2->{id}, " ", Widget::made_count(), "\n";
