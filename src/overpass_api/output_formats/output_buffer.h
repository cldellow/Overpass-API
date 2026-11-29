/** Copyright 2008, 2009, 2010, 2011, 2012, 2013, 2014, 2015, 2016, 2017, 2018 Roland Olbricht et al.
 *
 * This file is part of Overpass_API.
 *
 * Overpass_API is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as
 * published by the Free Software Foundation, either version 3 of the
 * License, or (at your option) any later version.
 *
 * Overpass_API is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with Overpass_API.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef DE__OSM3S___OVERPASS_API__OUTPUT_FORMATS__OUTPUT_BUFFER_H
#define DE__OSM3S___OVERPASS_API__OUTPUT_FORMATS__OUTPUT_BUFFER_H

#include "../../expat/escape_json.h"
#include "../../expat/escape_xml.h"
#include "coord_format.h"

#include <cstdio>

#include <iostream>
#include <string>
#include <type_traits>


/* Collects output and writes it to std::cout in one call per element, or per 64 KiB. */
class Output_Buffer
{
public:
  ~Output_Buffer() { flush(); }

  Output_Buffer& operator<<(const char* s) { buf.append(s); appended(); return *this; }
  Output_Buffer& operator<<(const std::string& s) { buf.append(s); appended(); return *this; }
  Output_Buffer& operator<<(char c) { buf.push_back(c); appended(); return *this; }

  Output_Buffer& operator<<(const Json_Escaped& e) { append_json_escaped(buf, e.s); appended(); return *this; }
  Output_Buffer& operator<<(const Xml_Escaped& e) { append_xml_escaped(buf, e.s); appended(); return *this; }

  Output_Buffer& operator<<(const Fixed7& f)
  {
    char tmp[64];
    unsigned int len = format_fixed7(f.value, tmp);
    if (!len)
      len = snprintf(tmp, sizeof(tmp), "%.7f", f.value);
    buf.append(tmp, len);
    appended();
    return *this;
  }

  template< typename T >
  typename std::enable_if< std::is_integral< T >::value, Output_Buffer& >::type operator<<(T value)
  {
    typedef typename std::make_unsigned< T >::type U;
    char tmp[24];
    char* end = tmp + sizeof(tmp);
    char* pos = end;
    U u = value;
    bool negative = std::is_signed< T >::value && value < 0;
    if (negative)
      u = U(0) - u;
    do
    {
      *--pos = '0' + u % 10;
      u /= 10;
    } while (u);
    if (negative)
      *--pos = '-';
    buf.append(pos, end - pos);
    appended();
    return *this;
  }

  void flush()
  {
    if (buf.empty())
      return;
    std::cout.write(buf.data(), buf.size());
    std::cout.setf(std::ios::fixed, std::ios::floatfield);
    std::cout.precision(7);
    buf.clear();
  }

private:
  void appended()
  {
    if (buf.size() >= 65536)
      flush();
  }

  std::string buf;
};


#endif
