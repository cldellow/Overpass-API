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

#include "../../expat/escape_json.h"
#include "../core/settings.h"
#include "../frontend/basic_formats.h"
#include "output_json.h"
#include "coord_format.h"
#include "output_buffer.h"


static Output_Buffer out;


bool Output_JSON::write_http_headers()
{
  out<<"Content-type: application/json\n";
  out.flush();
  return true;
}


void Output_JSON::write_payload_header
    (const std::string& db_dir, const std::string& timestamp, const std::string& area_timestamp)
{
  if (padding != "")
    out<<padding<<"(";

  out<<"{\n"
        "  \"version\": 0.6,\n"
        "  \"generator\": \"Overpass API "<<basic_settings().version<<" "
            <<basic_settings().source_hash.substr(0, 8)<<"\",\n"
        "  \"osm3s\": {\n"
	"    \"timestamp_osm_base\": \""<<timestamp<<"\",\n";
  if (area_timestamp != "")
    out<<"    \"timestamp_areas_base\": \""<<area_timestamp<<"\",\n";
  out<<"    \"copyright\": \"The data included in this document is from www.openstreetmap.org."
	" The data is made available under ODbL.\"\n"
        "  },\n";
  out<< "  \"elements\": [\n\n";
  out.flush();
}


void Output_JSON::write_footer()
{
  out<<"\n\n  ]"<<(messages != "" ? ",\n\"remark\": \"" + escape_cstr(messages) + "\"" : "")
      <<"\n}"<<(padding != "" ? ");\n" : "\n");
  out.flush();
}


void Output_JSON::display_remark(const std::string& text)
{
  messages += text;
}


void Output_JSON::display_error(const std::string& text)
{
  messages += text;
}


void handle_first_elem(bool& first_elem)
{
  if (!first_elem)
    out<<",\n";
  first_elem = false;
}


template< typename Id_Type >
void print_meta_json(const OSM_Element_Metadata_Skeleton< Id_Type >& meta,
		    const std::map< uint32, std::string >& users)
{
  out<<",\n  \"timestamp\": \""<<iso_string(meta.timestamp)<<"\""
        ",\n  \"version\": "<<meta.version<<
	",\n  \"changeset\": "<<meta.changeset;
  std::map< uint32, std::string >::const_iterator it = users.find(meta.user_id);
  if (it != users.end())
    out<<",\n  \"user\": \""<<escape_cstr(it->second)<<"\"";
  out<<",\n  \"uid\": "<<meta.user_id;
}


void print_tags(const std::vector< std::pair< std::string, std::string > >* tags)
{
  if (tags != 0 && !tags->empty())
  {
    std::vector< std::pair< std::string, std::string > >::const_iterator it = tags->begin();
    out<<",\n  \"tags\": {"
           "\n    \""<<escape_cstr(it->first)<<"\": \""<<escape_cstr(it->second)<<"\"";
    for (++it; it != tags->end(); ++it)
      out<<",\n    \""<<escape_cstr(it->first)<<"\": \""<<escape_cstr(it->second)<<"\"";
    out<<"\n  }";
  }
}


void Output_JSON::print_item(const Node_Skeleton& skel,
      const Opaque_Geometry& geometry,
      const std::vector< std::pair< std::string, std::string > >* tags,
      const OSM_Element_Metadata_Skeleton< Node::Id_Type >* meta,
      const std::map< uint32, std::string >* users,
      Output_Mode mode,
      const Feature_Action& action,
      const Node_Skeleton* new_skel,
      const Opaque_Geometry* new_geometry,
      const std::vector< std::pair< std::string, std::string > >* new_tags,
      const OSM_Element_Metadata_Skeleton< Node::Id_Type >* new_meta)
{
  handle_first_elem(first_elem);
  out<<"{\n"
        "  \"type\": \"node\"";
  if (mode.mode & Output_Mode::ID)
    out<<",\n  \"id\": "<<skel.id.val();

  if (mode.mode & (Output_Mode::COORDS | Output_Mode::GEOMETRY | Output_Mode::BOUNDS | Output_Mode::CENTER))
    out<<",\n  \"lat\": "<<Fixed7(geometry.center_lat())
        <<",\n  \"lon\": "<<Fixed7(geometry.center_lon());
  if (meta)
    print_meta_json(*meta, *users);

  print_tags(tags);
  out<<"\n}";
  out.flush();
}


void print_bounds(const Opaque_Geometry& geometry, Output_Mode mode)
{
  if ((mode.mode & Output_Mode::BOUNDS) && geometry.has_bbox())
    out<<",\n  \"bounds\": {\n"
        "    \"minlat\": "<<Fixed7(geometry.south())<<",\n"
        "    \"minlon\": "<<Fixed7(geometry.west())<<",\n"
        "    \"maxlat\": "<<Fixed7(geometry.north())<<",\n"
        "    \"maxlon\": "<<Fixed7(geometry.east())<<"\n"
        "  }";
  else if ((mode.mode & Output_Mode::CENTER) && geometry.has_center())
    out<<",\n  \"center\": {\n"
        "    \"lat\": "<<Fixed7(geometry.center_lat())<<",\n"
        "    \"lon\": "<<Fixed7(geometry.center_lon())<<"\n"
        "  }";
}


void Output_JSON::print_item(const Way_Skeleton& skel,
      const Opaque_Geometry& geometry,
      const std::vector< std::pair< std::string, std::string > >* tags,
      const OSM_Element_Metadata_Skeleton< Way::Id_Type >* meta,
      const std::map< uint32, std::string >* users,
      Output_Mode mode,
      const Feature_Action& action,
      const Way_Skeleton* new_skel,
      const Opaque_Geometry* new_geometry,
      const std::vector< std::pair< std::string, std::string > >* new_tags,
      const OSM_Element_Metadata_Skeleton< Way::Id_Type >* new_meta)
{
  handle_first_elem(first_elem);
  out<<"{\n"
        "  \"type\": \"way\"";
  if (mode.mode & Output_Mode::ID)
    out<<",\n  \"id\": "<<skel.id.val();

  if (meta)
    print_meta_json(*meta, *users);

  print_bounds(geometry, mode);

  if ((mode.mode & Output_Mode::NDS) != 0 && !skel.nds.empty())
  {
    std::vector< Node::Id_Type >::const_iterator it = skel.nds.begin();
    out<<",\n  \"nodes\": ["
           "\n    "<<it->val();
    for (++it; it != skel.nds.end(); ++it)
      out<<",\n    "<<it->val();
    out<<"\n  ]";
  }

  if ((mode.mode & Output_Mode::GEOMETRY) != 0 && geometry.has_faithful_way_geometry())
  {
    out<<",\n  \"geometry\": [";
    for (uint i = 0; i < geometry.way_size(); ++i)
    {
      if (geometry.way_pos_is_valid(i))
        out<<"\n    { \"lat\": "<<Fixed7(geometry.way_pos_lat(i))
            <<", \"lon\": "<<Fixed7(geometry.way_pos_lon(i))<<" }";
      else
        out<<"\n    null";

      if (i < geometry.way_size() - 1)
        out << ",";
    }
    out<<"\n  ]";
  }

  print_tags(tags);
  out<<"\n}";
  out.flush();
}


void Output_JSON::print_item(const Relation_Skeleton& skel,
      const Opaque_Geometry& geometry,
      const std::vector< std::pair< std::string, std::string > >* tags,
      const OSM_Element_Metadata_Skeleton< Relation::Id_Type >* meta,
      const std::map< uint32, std::string >* roles,
      const std::map< uint32, std::string >* users,
      Output_Mode mode,
      const Feature_Action& action,
      const Relation_Skeleton* new_skel,
      const Opaque_Geometry* new_geometry,
      const std::vector< std::pair< std::string, std::string > >* new_tags,
      const OSM_Element_Metadata_Skeleton< Relation::Id_Type >* new_meta)
{
  handle_first_elem(first_elem);
  out<<"{\n"
        "  \"type\": \"relation\"";
  if (mode.mode & Output_Mode::ID)
    out<<",\n  \"id\": "<<skel.id.val();

  if (meta)
    print_meta_json(*meta, *users);

  print_bounds(geometry, mode);

  if (roles && (mode.mode & Output_Mode::MEMBERS) != 0 && !skel.members.empty())
  {
    out<<",\n  \"members\": [";
    for (uint i = 0; i < skel.members.size(); i++)
    {
      std::map< uint32, std::string >::const_iterator rit = roles->find(skel.members[i].role);
      out<< (i == 0 ? "" : ",");
      out <<"\n    {"
            "\n      \"type\": \""<<member_type_name(skel.members[i].type)<<
            "\",\n      \"ref\": "<<skel.members[i].ref.val()<<
            ",\n      \"role\": \""<<escape_cstr(rit != roles->end() ? rit->second : "???") << "\"";

      if (skel.members[i].type == Relation_Entry::NODE &&
          geometry.has_faithful_relation_geometry() && geometry.relation_pos_is_valid(i))
        out<<",\n      \"lat\": "<<Fixed7(geometry.relation_pos_lat(i))
            <<",\n      \"lon\": "<<Fixed7(geometry.relation_pos_lon(i));

      if (skel.members[i].type == Relation_Entry::WAY && geometry.has_faithful_relation_geometry())
      {
        out<<",\n      \"geometry\": [";
        for (uint j = 0; j < geometry.relation_way_size(i); ++j)
        {
          if (geometry.relation_pos_is_valid(i, j))
          {
            out<<"\n         { \"lat\": "<<Fixed7(geometry.relation_pos_lat(i, j))
                <<", \"lon\": "<<Fixed7(geometry.relation_pos_lon(i, j))<<" }";
          }
          else
            out<<"\n         null";
          if (j < geometry.relation_way_size(i) - 1)
            out << ",";
        }
        out<<"\n      ]";
      }

      out<<"\n    }";
    }
    out<<"\n  ]";
  }

  print_tags(tags);
  out<<"\n}";
  out.flush();
}


void print_geometry(const Opaque_Geometry& geometry, const std::string& indent)
{
  if (geometry.has_components())
  {
    out<<"{"
        "\n"<<indent<<"  \"type\": \"GeometryCollection\","
        "\n"<<indent<<"  \"geometries\": [";

    bool first_printed = true;
    const std::vector< Opaque_Geometry* >* components = geometry.get_components();
    for (std::vector< Opaque_Geometry* >::const_iterator it = components->begin(); it != components->end(); ++it)
    {
      if (*it && (*it)->has_center())
      {
        if (first_printed)
          first_printed = false;
        else
          out<<",";

        out<<"\n"<<indent<<"    ";
        print_geometry(**it, indent + "    ");
      }
    }

    out<<"\n"<<indent<<"  ]\n"<<indent<<"}";
  }
  else if (geometry.has_line_geometry())
  {
    out<<"{"
        "\n"<<indent<<"  \"type\": \"LineString\","
        "\n"<<indent<<"  \"coordinates\": [";

    const std::vector< Point_Double >* line = geometry.get_line_geometry();
    for (std::vector< Point_Double >::const_iterator it = line->begin(); it != line->end(); ++it)
      out<<(it == line->begin() ? "" : ",")<<"\n"<<indent<<"    ["
          <<Fixed7(it->lon)<<", "
          <<Fixed7(it->lat)<<"]";

    out<<"\n"<<indent<<"  ]\n"<<indent<<"}";
  }
  else if (geometry.has_multiline_geometry())
  {
    out<<"{"
        "\n"<<indent<<"  \"type\": \"Polygon\","
        "\n"<<indent<<"  \"coordinates\": [";

    const std::vector< std::vector< Point_Double > >* linestrings = geometry.get_multiline_geometry();
    for (std::vector< std::vector< Point_Double > >::const_iterator iti = linestrings->begin();
        iti != linestrings->end(); ++iti)
    {
      out<<(iti == linestrings->begin() ? "" : ",")<<"\n"<<indent<<"    [";
      for (std::vector< Point_Double >::const_iterator it = iti->begin(); it != iti->end(); ++it)
        out<<(it == iti->begin() ? "" : ",")<<"\n"<<indent<<"      ["
            <<Fixed7(it->lon)<<", "
            <<Fixed7(it->lat)<<"]";
      out<<"\n"<<indent<<"    ]";
    }

    out<<"\n"<<indent<<"  ]\n"<<indent<<"}";
  }
  else if (geometry.has_center())
    out<<"{"
        "\n"<<indent<<"  \"type\": \"Point\","
        "\n"<<indent<<"  \"coordinates\": [ "
        <<Fixed7(geometry.center_lon())<<", "
        <<Fixed7(geometry.center_lat())<<" ]"
    "\n"<<indent<<"}";
}


void print_geometry(const Opaque_Geometry& geometry, Output_Mode mode)
{
  if ((mode.mode & Output_Mode::GEOMETRY) && (geometry.has_center()))
  {
    out<<",\n  \"geometry\": ";
    print_geometry(geometry, "  ");
  }
  else if ((mode.mode & Output_Mode::BOUNDS) && geometry.has_bbox())
    out<<",\n  \"geometry\": {"
        "\n    \"type\": \"Polygon\","
        "\n    \"coordinates\": ["
        "\n      ["
            <<Fixed7(geometry.west())<<", "
            <<Fixed7(geometry.south())<<"]"
        ",\n      ["
            <<Fixed7(geometry.east())<<", "
            <<Fixed7(geometry.south())<<"]"
        ",\n      ["
            <<Fixed7(geometry.east())<<", "
            <<Fixed7(geometry.north())<<"]"
        ",\n      ["
            <<Fixed7(geometry.west())<<", "
            <<Fixed7(geometry.north())<<"]"
        ",\n      ["
            <<Fixed7(geometry.west())<<", "
            <<Fixed7(geometry.south())<<"]"
        "\n    ]\n  }";
  else if ((mode.mode & Output_Mode::CENTER) && geometry.has_center())
    out<<",\n  \"geometry\": {"
        "\n    \"type\": \"Point\","
        "\n    \"coordinates\": [ "
        <<Fixed7(geometry.center_lon())<<", "
        <<Fixed7(geometry.center_lat())<<" ]"
        "\n  }";
}


void Output_JSON::print_item(const Derived_Skeleton& skel,
      const Opaque_Geometry& geometry,
      const std::vector< std::pair< std::string, std::string > >* tags,
      Output_Mode mode,
      const Feature_Action& action)
{
  handle_first_elem(first_elem);
  out<<"{\n"
        "  \"type\": \""<<skel.type_name<<"\"";
  if (mode.mode & Output_Mode::ID)
    out<<",\n  \"id\": "<<skel.id.val();

  print_geometry(geometry, mode);
  print_tags(tags);
  out<<"\n}";
  out.flush();
}
