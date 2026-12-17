/**
 * @file        dht_version.h
 * @brief       The version of dht, written by libNIMA from libnima.yml.
 *
 * Change version: in libnima.yml, not this file. libNIMA writes it again on every
 * install, and its editor whenever it saves libnima.yml.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef DHT_VERSION_H
#define DHT_VERSION_H

#define DHT_VERSION_MAJOR      3
#define DHT_VERSION_MINOR      0
#define DHT_VERSION_PATCH      0

/** The version as one number, for #if DHT_VERSION >= DHT_VERSION_OF(1, 2, 0). */
#define DHT_VERSION_OF(major, minor, patch)  ((major) * 65536UL + (minor) * 256UL + (patch))
#define DHT_VERSION            DHT_VERSION_OF(DHT_VERSION_MAJOR, DHT_VERSION_MINOR, DHT_VERSION_PATCH)

/** The version as text, such as "1.2.0", made from the three numbers. */
#define DHT_VERSION_STRING     DHT_VERSION_TEXT(DHT_VERSION_MAJOR) "." \
                               DHT_VERSION_TEXT(DHT_VERSION_MINOR) "." \
                               DHT_VERSION_TEXT(DHT_VERSION_PATCH)
#define DHT_VERSION_TEXT(x)    DHT_VERSION_TEXT_(x)
#define DHT_VERSION_TEXT_(x)   #x

#endif /* DHT_VERSION_H */
