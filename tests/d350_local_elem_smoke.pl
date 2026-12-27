# D350: `local` on an array/hash ELEMENT must survive the element being
# replaced or deleted inside the local scope.  perl's hash/array element SVs
# are stable, but perlc's element assignment frees and replaces the cell
# (perl_hash_set_str__nolock / perl_array_set_impl do
# `perl_free(e->val); e->val = perl_clone(val)`), and `delete` removes it.  The
# old element-local save cached the raw cell pointer, so the scope-exit restore
# read/wrote freed memory — a nondeterministic `free(): invalid size` /
# heap-use-after-free abort (seen under load in the compiled Mojolicious app,
# where Mojo::Controller::render localizes @h{...} and then slice-assigns the
# same hash).  Fixed by saving the CONTAINER and the KEY (or the resolved
# index) instead of the cell, and re-resolving the current cell on restore
# (perl_local_save_hash_elem / perl_local_save_array_elem; LOCAL_HASH_ELEM /
# LOCAL_ARRAY_ELEM restore branches).  A deleted localized element is restored
# the way perl restores it (the element comes back).
#
# Everything printed here is defined: reading an undef value would emit a
# "Use of uninitialized value" warning under perl that perlc does not, and the
# harness diffs stdout+stderr.
use strict;
use warnings;

# 1. hash element local, element replaced in scope
{
    my %h = (k => "orig");
    {
        local $h{k} = "local";
        print "1a $h{k}\n";
        $h{k} = "replaced";
        print "1b $h{k}\n";
    }
    print "1c $h{k}\n";
}

# 2. array element local, element replaced in scope
{
    my @a = (1, 2, 3);
    {
        local $a[1] = "L";
        print "2a @a\n";
        $a[1] = "R";
        print "2b @a\n";
    }
    print "2c @a\n";
}

# 3. hash slice local, slice-assigned in scope (the render shape)
{
    my %h = (a => 1, b => 2, c => 3);
    {
        local @h{qw(a b c)} = (10, 20, 30);
        print "3a @h{qw(a b c)}\n";
        @h{qw(a b c)} = (100, 200, 300);
        print "3b @h{qw(a b c)}\n";
    }
    print "3c @h{qw(a b c)}\n";
}

# 4. hash element local, element deleted in scope -> restore recreates it
{
    my %h = (k => "orig");
    {
        local $h{k} = "L";
        delete $h{k};
        print "4a ", (exists $h{k} ? "exists" : "gone"), "\n";
    }
    print "4b $h{k}\n";
}

# 5. refcounted value (closure) in the element, replaced in scope
{
    my %h;
    my $f = sub { "orig" };
    $h{k} = $f;
    {
        local $h{k} = sub { "local" };
        $h{k} = sub { "replaced" };
        print "5a ", $h{k}->(), "\n";
    }
    print "5b ", $h{k}->(), "\n";
}