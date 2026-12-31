#pragma once
int ssh_setup(unsigned char *host, unsigned len, unsigned char *admin);
void ssh_session(void);
int wire_read(void *, unsigned);
int wire_write(const void *, unsigned);
int wire_wait(void);
int remote_shell(void);
int channel_read(unsigned char *);
int channel_write(const void *, unsigned);
void terminal_size(unsigned, unsigned);
