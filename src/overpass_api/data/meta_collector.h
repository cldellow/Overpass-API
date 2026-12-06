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

#ifndef DE__OSM3S___OVERPASS_API__STATEMENTS__META_COLLECTOR_H
#define DE__OSM3S___OVERPASS_API__STATEMENTS__META_COLLECTOR_H

#include <algorithm>
#include <map>
#include <set>
#include <vector>

#include "../../template_db/block_backend.h"
#include "../../template_db/random_file.h"
#include "../../template_db/transaction.h"
#include "../core/datatypes.h"
#include "../core/settings.h"
#include "filenames.h"


template< typename Index, typename Id_Type >
struct Meta_Collector
{
public:
  // With only_items, get answers only for the elements of items: other metadata is skipped unread.
  template< typename Object >
  Meta_Collector(const std::map< Index, std::vector< Object > >& items,
      Transaction& transaction, const File_Properties* meta_file_prop = 0, bool only_items = false);

  Meta_Collector(const Ranges< Index >& used_ranges,
      Transaction& transaction, const File_Properties* meta_file_prop = 0);

  void reset();
  const OSM_Element_Metadata_Skeleton< Id_Type >* get
      (const Index& index, Id_Type ref);
  const OSM_Element_Metadata_Skeleton< Id_Type >* get
      (const Index& index, Id_Type ref, uint64 timestamp);

  ~Meta_Collector()
  {
    delete last_index;
    delete current_index;
    delete range_it;
    delete db_it;
    delete meta_db;
  }

private:
  std::set< Index > used_indices;
  // Sorted ids per index when only_items is set, else empty.
  std::map< Index, std::vector< Id_Type > > wanted_ids;
  Ranges< Index > used_ranges;
  Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >* meta_db;
  typename Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >
      ::Discrete_Iterator* db_it;
  typename Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >
      ::Range_Iterator* range_it;
  Index* current_index;
  Index* last_index;
  // Sorted by (ref, timestamp), without duplicates: a flat replacement for a std::set,
  // which is filled once per index and then only searched.
  std::vector< OSM_Element_Metadata_Skeleton< Id_Type > > current_objects;

  void update_current_objects(const Index&);
  void collect_current_index();
  void sort_current_objects();
};


template< typename Index, typename Object >
struct Attic_Meta_Collector
{
public:
  Attic_Meta_Collector(const std::map< Index, std::vector< Attic< Object > > >& items,
                       Transaction& transaction, bool turn_on);

  const OSM_Element_Metadata_Skeleton< typename Object::Id_Type >* get
      (const Index& index, typename Object::Id_Type ref, uint64 timestamp = NOW);

private:
  Meta_Collector< Index, typename Object::Id_Type > current;
  Meta_Collector< Index, typename Object::Id_Type > attic;
};


/** Implementation --------------------------------------------------------- */

template< typename Index, typename Object >
void generate_index_query
  (std::set< Index >& indices,
   const std::map< Index, std::vector< Object > >& items)
{
  for (auto it = items.begin(); it != items.end(); ++it)
    indices.insert(it->first);
}


template< typename Index, typename Id_Type >
template< typename Object >
Meta_Collector< Index, Id_Type >::Meta_Collector
    (const std::map< Index, std::vector< Object > >& items,
     Transaction& transaction, const File_Properties* meta_file_prop, bool only_items)
  : meta_db(0), db_it(0), range_it(0), current_index(0), last_index(0)
{
  if (!meta_file_prop)
    return;

  generate_index_query(used_indices, items);
  if (only_items)
  {
    for (auto it = items.begin(); it != items.end(); ++it)
    {
      std::vector< Id_Type >& ids = wanted_ids[it->first];
      for (auto it2 = it->second.begin(); it2 != it->second.end(); ++it2)
        ids.push_back(it2->id);
      std::sort(ids.begin(), ids.end());
    }
  }
  meta_db = new Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >
      (transaction.data_index(meta_file_prop));

  reset();
}


template< typename Index, typename Id_Type >
Meta_Collector< Index, Id_Type >::Meta_Collector
    (const Ranges< Index >& used_ranges_,
     Transaction& transaction, const File_Properties* meta_file_prop)
  : used_ranges(used_ranges_), meta_db(0), db_it(0), range_it(0), current_index(0), last_index(0)
{
  if (!meta_file_prop)
    return;

  meta_db = new Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >
      (transaction.data_index(meta_file_prop));

  reset();
}


template< typename Index, typename Id_Type >
void Meta_Collector< Index, Id_Type >::reset()
{
  if (!meta_db)
    return;

  delete db_it;
  db_it = 0;
  delete range_it;
  range_it = 0;
  delete current_index;
  current_index = 0;
  delete last_index;
  last_index = 0;

  if (used_ranges.empty())
  {
    if (!used_indices.empty())
      last_index = new Index(*used_indices.begin());

    db_it = new typename Block_Backend< Index, OSM_Element_Metadata_Skeleton< Id_Type >, typename std::set< Index >::const_iterator >
        ::Discrete_Iterator(meta_db->discrete_begin(used_indices.begin(), used_indices.end()));

    if (!(*db_it == meta_db->discrete_end()))
      current_index = new Index(db_it->index());
    collect_current_index();
    sort_current_objects();
  }
  else
  {
    last_index = new Index(used_ranges.begin().lower_bound());
    range_it = new auto(meta_db->range_begin(used_ranges));

    if (!(*range_it == meta_db->range_end()))
      current_index = new Index(range_it->index());
    while (!(*range_it == meta_db->range_end()) && (*current_index == range_it->index()))
    {
      current_objects.push_back(range_it->object());
      ++(*range_it);
    }
    sort_current_objects();
  }
}


template< typename Index, typename Id_Type >
void Meta_Collector< Index, Id_Type >::update_current_objects(const Index& index)
{
  current_objects.clear();
  if (last_index)
    *last_index = index;

  if (db_it)
  {
    while (!(*db_it == meta_db->discrete_end()) && (db_it->index() < index))
      ++(*db_it);
    if (!(*db_it == meta_db->discrete_end()))
      *current_index = db_it->index();
    collect_current_index();
    sort_current_objects();
  }
  else if (range_it)
  {
    while (!(*range_it == meta_db->range_end()) && (range_it->index() < index))
      ++(*range_it);
    if (!(*range_it == meta_db->range_end()))
      *current_index = range_it->index();
    while (!(*range_it == meta_db->range_end()) && (*current_index == range_it->index()))
    {
      current_objects.push_back(range_it->object());
      ++(*range_it);
    }
    sort_current_objects();
  }
}


template< typename Index, typename Id_Type >
void Meta_Collector< Index, Id_Type >::collect_current_index()
{
  if (wanted_ids.empty())
  {
    while (!(*db_it == meta_db->discrete_end()) && (*current_index == db_it->index()))
    {
      current_objects.push_back(db_it->object());
      ++(*db_it);
    }
    return;
  }

  // Metadata records have a fixed size and start with the element's id: test that in place.
  auto wanted_it = wanted_ids.find(*current_index);
  while (!(*db_it == meta_db->discrete_end()) && (*current_index == db_it->index()))
  {
    if (wanted_it != wanted_ids.end())
    {
      for (const uint8* ptr = db_it->objects_begin(); ptr < db_it->objects_end();
          ptr += OSM_Element_Metadata_Skeleton< Id_Type >::size_of((void*)ptr))
      {
        if (std::binary_search(wanted_it->second.begin(), wanted_it->second.end(), Id_Type((void*)ptr)))
          current_objects.push_back(OSM_Element_Metadata_Skeleton< Id_Type >((void*)ptr));
      }
    }
    db_it->skip_index();
  }
}


template< typename Index, typename Id_Type >
void Meta_Collector< Index, Id_Type >::sort_current_objects()
{
  // Keep the first of equal elements, as std::set::insert did.
  if (!std::is_sorted(current_objects.begin(), current_objects.end()))
    std::stable_sort(current_objects.begin(), current_objects.end());
  current_objects.erase(std::unique(current_objects.begin(), current_objects.end(),
      [](const OSM_Element_Metadata_Skeleton< Id_Type >& a, const OSM_Element_Metadata_Skeleton< Id_Type >& b)
      { return !(a < b) && !(b < a); }), current_objects.end());
}


template< typename Index, typename Id_Type >
const OSM_Element_Metadata_Skeleton< Id_Type >* Meta_Collector< Index, Id_Type >::get
    (const Index& index, Id_Type ref)
{
  if (!meta_db)
    return 0;

  if (current_index && index < *last_index)
    reset();
  if (current_index && *current_index < index)
    update_current_objects(index);

  auto it = std::lower_bound(current_objects.begin(), current_objects.end(),
      OSM_Element_Metadata_Skeleton< Id_Type >(ref));
  if (it != current_objects.end() && it->ref == ref)
    return &*it;
  else
    return 0;
}


template< typename Index, typename Id_Type >
const OSM_Element_Metadata_Skeleton< Id_Type >* Meta_Collector< Index, Id_Type >::get
    (const Index& index, Id_Type ref, uint64 timestamp)
{
  if (!meta_db)
    return 0;

  if (current_index && index < *last_index)
    reset();
  if (current_index && *current_index < index)
    update_current_objects(index);

  auto it = std::lower_bound(current_objects.begin(), current_objects.end(),
      OSM_Element_Metadata_Skeleton< Id_Type >(ref, timestamp));
  if (it == current_objects.begin())
    return 0;
  --it;
  if (it->ref == ref)
    return &*it;
  else
    return 0;
}


template< typename Index, typename Object >
Attic_Meta_Collector< Index, Object >::Attic_Meta_Collector(
    const std::map< Index, std::vector< Attic< Object > > >& items, Transaction& transaction, bool turn_on)
    : current(items, transaction, turn_on ? current_meta_file_properties< Object >() : 0),
    attic(items, transaction, turn_on ? attic_meta_file_properties< Object >() : 0)
{}


template< typename Index, typename Object >
const OSM_Element_Metadata_Skeleton< typename Object::Id_Type >* Attic_Meta_Collector< Index, Object >::get(
    const Index& index, typename Object::Id_Type ref, uint64 timestamp)
{
  const OSM_Element_Metadata_Skeleton< typename Object::Id_Type >* meta
      = current.get(index, ref, timestamp);
  if (meta)
    return meta;
  return attic.get(index, ref, timestamp);
}


#endif
