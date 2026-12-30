#pragma once
#include <linux/netlink.h>

// Only accept the kernel port, using the sender address set by the socket.
// Return zero for a userspace sender and report a lost event on truncation.
static ssize_t kernel_datagram(int fd,char *data,size_t cap) {
    struct sockaddr_nl src={0};
    socklen_t len=sizeof src;
    ssize_t n=recvfrom(fd,data,cap,MSG_TRUNC|MSG_DONTWAIT,(struct sockaddr *)&src,&len);
    if (n<0) return -1;
    if (len!=sizeof src || src.nl_family!=AF_NETLINK || src.nl_pid!=0) return 0;
    if (!n || (size_t)n>cap) { errno=ENOBUFS; return -1; }
    return n;
}
