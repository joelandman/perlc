# D372 smoke: `require File::Glob` must NOT inline the real XS-dependent
# File/Glob.pm (which dies on the GLOB_CSH() XS call at File/Glob.pm:66).
# File::Glob is now in inlineModules' PRAGMAS set, so the require is a
# native no-op — the same treatment File::Spec/File::Path/File::Find get.
require File::Glob;
print join(",", File::Glob::bsd_glob(__FILE__)), "\n";
print "csh=", File::Glob::GLOB_CSH(), "\n";