namespace sudo {

    extern int sudo_mode;
    // Set the current sudo mode. Returns 0 if successful, 1 if error
    int set_sudo_mode(int);
    
}