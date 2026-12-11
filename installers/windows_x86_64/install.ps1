Write-Host "No support, sorry. Forx does not ship a native Windows x86-64 compiler or runtime yet." -ForegroundColor Red
Write-Host "The current compiler emits Linux ELF/System V code and depends on POSIX runtime APIs."
exit 1
