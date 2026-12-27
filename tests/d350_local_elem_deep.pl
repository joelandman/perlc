# D350 deep: element `local` save/restore across the shapes that invalidate a
# cached cell pointer — in-scope replacement (perl_hash_set_str__nolock /
# perl_array_set_impl free and replace the cell), deletion, die/eval unwinding,
# nested scopes, negative indices, refcounted values, the deref forms
# (local $ref->{k} / local $ref->[i]), bare element locals, multiple element
# locals in one scope, and a sub boundary.  The key is captured at local time
# (the save clones it), so reassigning the key variable afterwards does not
# move the localization.  See the smoke test header for the defect.
#
# No undef value is ever stringified (perl would warn, perlc would not, and the
# harness diffs stdout+stderr); defined/exists checks are used instead.  No $@
# is printed (die locations differ).  No hash iteration (order differs).
use strict;
use warnings;

# 1. nested local scopes, both replaced in their scopes
{
    my %h = (k => 1);
    {
        local $h{k} = 2;
        {
            local $h{k} = 3;
            $h{k} = 99;
            print "1a $h{k}\n";
        }
        print "1b $h{k}\n";
        $h{k} = 98;
    }
    print "1c $h{k}\n";
}

# 2. die inside the local scope, caught by eval -> element still restored
{
    my %h = (k => "orig");
    eval {
        local $h{k} = "L";
        $h{k} = "R";
        die "boom\n";
    };
    print "2 $h{k}\n";
}

# 3. negative array index resolves at local time
{
    my @a = (10, 20, 30);
    {
        local $a[-1] = "L";
        print "3a @a\n";
        $a[2] = "R";
        print "3b @a\n";
    }
    print "3c @a\n";
}

# 4. refcounted value (arrayref) in the element, replaced in scope
{
    my @a;
    my $r = [1, 2, 3];
    $a[0] = $r;
    {
        local $a[0] = [9];
        $a[0] = [8];
        print "4a @{$a[0]}\n";
    }
    print "4b @{$a[0]}\n";
}

# 5. deref hash form: named and anonymous containers
{
    my %h = (k => "orig");
    my $href = \%h;
    {
        local $href->{k} = "L";
        $href->{k} = "R";
        print "5a $href->{k}\n";
    }
    print "5b $h{k}\n";

    my $ar = {k => "orig2"};
    {
        local $ar->{k} = "L";
        $ar->{k} = "R";
        print "5c $ar->{k}\n";
    }
    print "5d $ar->{k}\n";
}

# 6. deref array form
{
    my @a = (1, 2, 3);
    my $aref = \@a;
    {
        local $aref->[1] = "L";
        $aref->[1] = "R";
        print "6a $aref->[1]\n";
    }
    print "6b $a[1]\n";
}

# 7. bare element local (no RHS) localizes to undef, restores after
{
    my %h = (k => "orig");
    {
        local $h{k};
        print "7a ", (defined $h{k} ? "def" : "undef"), "\n";
        $h{k} = "changed";
        print "7b $h{k}\n";
    }
    print "7c $h{k}\n";
}

# 8. multiple element locals in one scope, all restored
{
    my %h = (a => 1, b => 2);
    my @a = (10, 20);
    {
        local $h{a} = "A";
        local $h{b} = "B";
        local $a[0] = "X";
        local $a[1] = "Y";
        $h{a} = "a2"; $h{b} = "b2"; $a[0] = "x2"; $a[1] = "y2";
        print "8a $h{a}$h{b}$a[0]$a[1]\n";
    }
    print "8b $h{a}$h{b}$a[0]$a[1]\n";
}

# 9. sub boundary: localize a caller hash element through a ref, restore on return
sub localize_elem {
    my ($href, $key, $val) = @_;
    local $href->{$key} = $val;
    return "inside $href->{$key}";
}
{
    my %h = (k => "orig");
    print "9a ", localize_elem(\%h, "k", "L"), "\n";
    print "9b $h{k}\n";
}

# 10. key captured at local time (reassigning the key variable does not move it)
{
    my %h = (k => "orig");
    my $key = "k";
    {
        local $h{$key} = "L";
        $key = "other";
        $h{k} = "replaced";
        print "10a $h{k}\n";
    }
    print "10b $h{k}\n";
}

# 11. string values with spaces and punctuation survive the round trip
{
    my %h = (k => "orig value");
    {
        local $h{k} = "local, value with spaces!";
        $h{k} = "replaced value";
        print "11a $h{k}\n";
    }
    print "11b $h{k}\n";
}