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

#ifndef DE__OSM3S___OVERPASS_API__DATA__TAG_STORE_H
#define DE__OSM3S___OVERPASS_API__DATA__TAG_STORE_H


#include "abstract_processing.h"
#include "filenames.h"
#include "../core/datatypes.h"
#include "../../template_db/block_backend.h"
#include "../../template_db/transaction.h"
#include "../core/tag_list.h"

#include <algorithm>
#include <deque>
#include <map>
#include <string>
#include <vector>


template< typename Id_Type >
using Tag_Refs_By_Id = std::map< Id_Type, Tag_List >;


template< typename Index, typename Object >
class Tag_Store
{
public:
  Tag_Store(Transaction& transaction);
  ~Tag_Store();

  void prefetch_all(const std::map< Index, std::vector< Object > >& elems);
  void prefetch_chunk(const std::map< Index, std::vector< Object > >& elems,
      typename Object::Id_Type lower_id_bound, typename Object::Id_Type upper_id_bound);
  void prefetch_all(const std::map< Index, std::vector< Attic< Object > > >& elems);
  void prefetch_chunk(const std::map< Index, std::vector< Attic< Object > > >& elems,
      typename Object::Id_Type lower_id_bound, typename Object::Id_Type upper_id_bound);

  const std::vector< std::pair< std::string, std::string > >* get(const Index& index, const Object& elem);
  const Tag_List* get_refs(const Index& index, const Object& elem);

private:
  std::map< typename Object::Id_Type, std::vector< std::pair< std::string, std::string > > > tags_by_id;
  std::deque< std::pair< std::string, std::string > > tag_pool;
  Tag_Refs_By_Id< typename Object::Id_Type > refs_by_id;
  Tag_List scratch;
  Transaction* transaction;
  bool use_index;
  Index stored_index;
  Ranges< Tag_Index_Local > ranges;
  std::map< uint32, std::vector< typename Object::Id_Type > > ids_by_coarse;
  std::map< uint32, std::vector< Attic< typename Object::Id_Type > > > attic_ids_by_coarse;
  Block_Backend< Tag_Index_Local, typename Object::Id_Type >* items_db;
  typename Block_Backend< Tag_Index_Local, typename Object::Id_Type >::Range_Iterator* tag_it;
  Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > >* attic_items_db;
  typename Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > >::Range_Iterator* attic_tag_it;
};


template< >
class Tag_Store< Uint31_Index, Derived_Structure >
{
public:
  Tag_Store(Transaction& transaction) {}
  Tag_Store() {}

  void prefetch_all(const std::map< Uint31_Index, std::vector< Derived_Structure > >& elems) {}
  void prefetch_chunk(const std::map< Uint31_Index, std::vector< Derived_Structure > >& elems,
      Derived_Structure::Id_Type lower_id_bound, Derived_Structure::Id_Type upper_id_bound) {}

  const std::vector< std::pair< std::string, std::string > >* get(
      const Uint31_Index& index, const Derived_Structure& elem) const { return &elem.tags; }

  const Tag_List* get_refs(const Uint31_Index& index, const Derived_Structure& elem)
  {
    make_tag_list(elem.tags, scratch);
    return &scratch;
  }

private:
  Tag_List scratch;
};


template< class Id_Type >
void collect_attic_tags
  (std::map< Id_Type, std::vector< std::pair< std::string, std::string > > >& tags_by_id,
   const Block_Backend< Tag_Index_Local, Id_Type >& current_items_db,
   typename Block_Backend< Tag_Index_Local, Id_Type >::Range_Iterator& current_tag_it,
   const Block_Backend< Tag_Index_Local, Attic< Id_Type > >& attic_items_db,
   typename Block_Backend< Tag_Index_Local, Attic< Id_Type > >::Range_Iterator& attic_tag_it,
   const std::vector< Attic< Id_Type > >& id_vec, uint32 coarse_index)
{
  std::map< Attic< Id_Type >, std::vector< std::pair< std::string, std::string > > > found_tags;

  // Collect all id-matched tag information from the current tags
  while ((!(current_tag_it == current_items_db.range_end())) &&
      ((tag_coarse_index(current_tag_it)) < coarse_index))
    ++current_tag_it;
  while ((!(current_tag_it == current_items_db.range_end())) &&
      ((tag_coarse_index(current_tag_it)) == coarse_index))
  {
    typename std::vector< Attic< Id_Type > >::const_iterator it_id
        = std::lower_bound(id_vec.begin(), id_vec.end(), Attic< Id_Type >(current_tag_it.object(), 0ull));
    typename std::vector< Attic< Id_Type > >::const_iterator it_id_end
        = std::upper_bound(id_vec.begin(), id_vec.end(), Attic< Id_Type >
            (current_tag_it.object(), 0xffffffffffffffffull));
    if (it_id != it_id_end)
      found_tags[Attic< Id_Type >(current_tag_it.object(), 0xffffffffffffffffull)].push_back
          (std::make_pair(current_tag_it.index().key, current_tag_it.index().value));
    ++current_tag_it;
  }

  // Collect all id-matched tag information that is younger than the respective timestamp from the attic tags
  while ((!(attic_tag_it == attic_items_db.range_end())) &&
      ((tag_coarse_index(attic_tag_it)) < coarse_index))
    ++attic_tag_it;
  while ((!(attic_tag_it == attic_items_db.range_end())) &&
      ((tag_coarse_index(attic_tag_it)) == coarse_index))
  {
    typename std::vector< Attic< Id_Type > >::const_iterator it_id
        = std::lower_bound(id_vec.begin(), id_vec.end(), Attic< Id_Type >(attic_tag_it.object(), 0ull));
    typename std::vector< Attic< Id_Type > >::const_iterator it_id_end
        = std::upper_bound(id_vec.begin(), id_vec.end(), attic_tag_it.object());
    if (it_id != it_id_end)
      found_tags[attic_tag_it.object()].push_back
          (std::make_pair(attic_tag_it.index().key, attic_tag_it.index().value));
    ++attic_tag_it;
  }

  // The entries of tags_by_id this call adds to. Only these can hold empty placeholder tags
  // afterwards: tags_by_id accumulates over the calls for a chunk, and earlier calls removed theirs.
  std::vector< std::vector< std::pair< std::string, std::string > >* > touched;

  // Actually take for each object and key of the multiple versions only the oldest valid version
  for (typename std::map< Attic< Id_Type >, std::vector< std::pair< std::string, std::string > > >
          ::const_iterator
      it = found_tags.begin(); it != found_tags.end(); ++it)
  {
    typename std::vector< Attic< Id_Type > >::const_iterator it_id
        = std::lower_bound(id_vec.begin(), id_vec.end(), Attic< Id_Type >(it->first, 0ull));
    typename std::vector< Attic< Id_Type > >::const_iterator it_id_end
        = std::upper_bound(id_vec.begin(), id_vec.end(), it->first);
    while (it_id != it_id_end)
    {
      std::vector< std::pair< std::string, std::string > >& obj_vec = tags_by_id[*it_id];
      touched.push_back(&obj_vec);
      std::vector< std::pair< std::string, std::string > >::const_iterator last_added_it = it->second.end();
      for (std::vector< std::pair< std::string, std::string > >::const_iterator
          it_source = it->second.begin(); it_source != it->second.end(); ++it_source)
      {
        if (last_added_it != it->second.end())
        {
          if (last_added_it->first == it_source->first)
          {
            obj_vec.push_back(*it_source);
            continue;
          }
          else
            last_added_it = it->second.end();
        }

        std::vector< std::pair< std::string, std::string > >::const_iterator it_obj = obj_vec.begin();
        for (; it_obj != obj_vec.end(); ++it_obj)
        {
          if (it_obj->first == it_source->first)
            break;
        }
        if (it_obj == obj_vec.end())
        {
          obj_vec.push_back(*it_source);
          last_added_it = it_source;
        }
      }
      ++it_id;
    }
  }

  // Remove empty tags. They are placeholders for tags added later than each timestamp in question.
  for (auto obj_vec : touched)
  {
    for (typename std::vector< std::pair< std::string, std::string > >::size_type
        i = 0; i < obj_vec->size(); )
    {
      if ((*obj_vec)[i].second == void_tag_value())
      {
        (*obj_vec)[i] = obj_vec->back();
        obj_vec->pop_back();
      }
      else
        ++i;
    }
  }
}


template< class Id_Type >
void collect_attic_tags
  (std::map< Id_Type, std::vector< std::pair< std::string, std::string > > >& tags_by_id,
   const Block_Backend< Tag_Index_Local, Id_Type >& current_items_db,
   typename Block_Backend< Tag_Index_Local, Id_Type >::Range_Iterator& current_tag_it,
   const Block_Backend< Tag_Index_Local, Attic< Id_Type > >& attic_items_db,
   typename Block_Backend< Tag_Index_Local, Attic< Id_Type > >::Range_Iterator& attic_tag_it,
   std::map< uint32, std::vector< Attic< Id_Type > > >& ids_by_coarse,
   uint32 coarse_index,
   Id_Type lower_id_bound, Id_Type upper_id_bound)
{
  std::vector< Attic< Id_Type > > id_vec = ids_by_coarse[coarse_index];

  if (!(upper_id_bound == Id_Type()))
  {
    typename std::vector< Attic< Id_Type > >::iterator it_id
        = std::lower_bound(id_vec.begin(), id_vec.end(),
                           Attic< Id_Type >(upper_id_bound, 0ull));
    id_vec.erase(it_id, id_vec.end());
  }
  if (!(lower_id_bound == Id_Type()))
  {
    typename std::vector< Attic< Id_Type > >::iterator it_id
        = std::lower_bound(id_vec.begin(), id_vec.end(),
                           Attic< Id_Type >(lower_id_bound, 0ull));
    id_vec.erase(id_vec.begin(), it_id);
  }

  collect_attic_tags< Id_Type >(tags_by_id, current_items_db, current_tag_it, attic_items_db, attic_tag_it,
      id_vec, coarse_index);
}


// Whether the sorted ids contain id. cursor is where the previous lookup ended: the tag entries of
// one tag come in ascending id order, so the search gallops forward from there, and starts over
// only when id isn't greater than the id before the cursor.
template< class Id_Type >
bool contains_from_cursor(const std::vector< Id_Type >& ids,
    typename std::vector< Id_Type >::const_iterator& cursor, const Id_Type& id)
{
  if (cursor != ids.begin() && !(*(cursor - 1) < id))
    cursor = ids.begin();
  typename std::vector< Id_Type >::size_type remaining = ids.end() - cursor;
  typename std::vector< Id_Type >::size_type bound = 1;
  while (bound < remaining && cursor[bound] < id)
    bound *= 2;
  cursor = std::lower_bound(cursor + bound/2, cursor + std::min(bound, remaining), id);
  return cursor != ids.end() && !(id < *cursor);
}


template< class Id_Type >
void collect_tags
  (std::map< Id_Type, std::vector< std::pair< std::string, std::string > > >& tags_by_id,
   const Block_Backend< Tag_Index_Local, Id_Type >& items_db,
   typename Block_Backend< Tag_Index_Local, Id_Type >::Range_Iterator& tag_it,
   const std::vector< Id_Type >& ids, uint32 coarse_index)
{
  typename std::vector< Id_Type >::const_iterator cursor = ids.begin();
  while ((!(tag_it == items_db.range_end())) &&
      ((tag_coarse_index(tag_it)) < coarse_index))
    ++tag_it;
  while ((!(tag_it == items_db.range_end())) &&
      ((tag_coarse_index(tag_it)) == coarse_index))
  {
    if (contains_from_cursor(ids, cursor, tag_it.object()))
      tags_by_id[tag_it.object()].push_back
          (std::make_pair(tag_it.index().key, tag_it.index().value));
    ++tag_it;
  }
}


template< class Id_Type >
void collect_tags_framed
  (Tag_Refs_By_Id< Id_Type >& refs_by_id,
   std::deque< std::pair< std::string, std::string > >& tag_pool,
   const Block_Backend< Tag_Index_Local, Id_Type >& items_db,
   typename Block_Backend< Tag_Index_Local, Id_Type >::Range_Iterator& tag_it,
   std::map< uint32, std::vector< Id_Type > >& ids_by_coarse,
   uint32 coarse_index,
   Id_Type lower_id_bound, Id_Type upper_id_bound)
{
  const std::vector< Id_Type >& ids = ids_by_coarse[coarse_index];
  typename std::vector< Id_Type >::const_iterator cursor = ids.begin();
  // Most of a cell's tag entries belong to other elements: reject those with one bit test.
  Id_Bit_Filter id_filter(ids);
  while ((!(tag_it == items_db.range_end())) &&
      ((tag_coarse_index(tag_it)) < coarse_index))
    ++tag_it;
  std::vector< const std::pair< std::string, std::string >* > key_values;
  std::vector< std::pair< Id_Type, uint32 > > found;
  // Scan each key/value's ids in place: they have a fixed size, and most belong to other elements.
  while ((!(tag_it == items_db.range_end())) &&
      ((tag_coarse_index(tag_it)) == coarse_index))
  {
    for (const uint8* ptr = tag_it.objects_begin(); ptr < tag_it.objects_end(); ptr += Id_Type::max_size_of())
    {
      Id_Type id((void*)ptr);
      if (id_filter.maybe_contains(id.val()) &&
        !(id < lower_id_bound) &&
        (id < upper_id_bound) &&
        contains_from_cursor(ids, cursor, id))
      {
        const Tag_Index_Local& idx = tag_it.index();
        if (key_values.empty() || key_values.back()->second != idx.value || key_values.back()->first != idx.key)
        {
          tag_pool.push_back(std::make_pair(idx.key, idx.value));
          key_values.push_back(&tag_pool.back());
        }
        found.push_back(std::make_pair(id, uint32(key_values.size() - 1)));
      }
    }
    tag_it.skip_index();
  }

  std::stable_sort(found.begin(), found.end(),
      [](const std::pair< Id_Type, uint32 >& a, const std::pair< Id_Type, uint32 >& b) { return a.first < b.first; });
  for (typename std::vector< std::pair< Id_Type, uint32 > >::const_iterator it = found.begin(); it != found.end(); )
  {
    typename std::vector< std::pair< Id_Type, uint32 > >::const_iterator end = it;
    while (end != found.end() && end->first == it->first)
      ++end;
    Tag_List& tags = refs_by_id[it->first];
    tags.reserve(tags.size() + (end - it));
    for (; it != end; ++it)
      tags.push_back(Tag_Ref(key_values[it->second]->first, key_values[it->second]->second));
  }
}


template< typename Index, typename Object >
Tag_Store< Index, Object >::Tag_Store(Transaction& transaction_)
    : transaction(&transaction_), use_index(false), items_db(0), tag_it(0),
    attic_items_db(0), attic_tag_it(0) {}


template< typename Index, typename Object >
void Tag_Store< Index, Object >::prefetch_all(const std::map< Index, std::vector< Object > >& elems)
{
  refs_by_id.clear();
  tag_pool.clear();
  use_index = true;
  generate_ids_by_coarse(ids_by_coarse, elems);
  ranges = formulate_range_query(ids_by_coarse);

  delete items_db;
  items_db = new Block_Backend< Tag_Index_Local, typename Object::Id_Type >(
      transaction->data_index(current_local_tags_file_properties< Object >()));

  delete tag_it;
  tag_it = new typename Block_Backend< Tag_Index_Local, typename Object::Id_Type >::Range_Iterator(
      items_db->range_begin(ranges));

  if (!ids_by_coarse.empty())
  {
    tags_by_id.clear();
    stored_index = ids_by_coarse.begin()->first;
    collect_tags< typename Object::Id_Type >(tags_by_id, *items_db, *tag_it,
        ids_by_coarse[stored_index.val()], stored_index.val());
  }
}


template< typename Index, typename Object >
void Tag_Store< Index, Object >::prefetch_chunk(const std::map< Index, std::vector< Object > >& elems,
    typename Object::Id_Type lower_id_bound, typename Object::Id_Type upper_id_bound)
{
  tags_by_id.clear();
  refs_by_id.clear();
  tag_pool.clear();

  // The coarse indices and ids of this chunk's elements only: no other tags are collected.
  ids_by_coarse.clear();
  generate_ids_by_coarse(ids_by_coarse, elems, lower_id_bound, upper_id_bound);

  Block_Backend< Tag_Index_Local, typename Object::Id_Type > items_db
      (transaction->data_index(current_local_tags_file_properties< Object >()));

  Ranges< Tag_Index_Local > ranges = formulate_range_query(ids_by_coarse);
  auto tag_it = items_db.range_begin(ranges);
  for (typename std::map< uint32, std::vector< typename Object::Id_Type > >::const_iterator
      it = ids_by_coarse.begin(); it != ids_by_coarse.end(); ++it)
    collect_tags_framed< typename Object::Id_Type >(refs_by_id, tag_pool, items_db, tag_it, ids_by_coarse, it->first,
		  lower_id_bound, upper_id_bound);
}


template< typename Index, typename Object >
void Tag_Store< Index, Object >::prefetch_all(const std::map< Index, std::vector< Attic< Object > > >& attic_items)
{
  refs_by_id.clear();
  tag_pool.clear();
  use_index = true;
  generate_ids_by_coarse(attic_ids_by_coarse, attic_items);
  ranges = formulate_range_query(attic_ids_by_coarse);

  delete items_db;
  items_db = new Block_Backend< Tag_Index_Local, typename Object::Id_Type >(
      transaction->data_index(current_local_tags_file_properties< Object >()));
  delete attic_items_db;
  attic_items_db = new Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > >(
      transaction->data_index(attic_local_tags_file_properties< Object >()));

  delete tag_it;
  tag_it = new typename Block_Backend< Tag_Index_Local, typename Object::Id_Type >::Range_Iterator(
      items_db->range_begin(ranges));
  delete attic_tag_it;
  attic_tag_it = new typename Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > >::Range_Iterator(
      attic_items_db->range_begin(ranges));

  if (!attic_ids_by_coarse.empty())
  {
    tags_by_id.clear();
    stored_index = attic_ids_by_coarse.begin()->first;
    collect_attic_tags< typename Object::Id_Type >(tags_by_id, *items_db, *tag_it, *attic_items_db, *attic_tag_it,
        attic_ids_by_coarse[stored_index.val()], stored_index.val());
  }
}


template< typename Index, typename Object >
void Tag_Store< Index, Object >::prefetch_chunk(const std::map< Index, std::vector< Attic< Object > > >& attic_items,
    typename Object::Id_Type lower_id_bound, typename Object::Id_Type upper_id_bound)
{
  // As for current elements: only this chunk's tags and ids are needed.
  tags_by_id.clear();
  refs_by_id.clear();
  tag_pool.clear();
  attic_ids_by_coarse.clear();
  generate_ids_by_coarse(attic_ids_by_coarse, attic_items, lower_id_bound, upper_id_bound);

  Block_Backend< Tag_Index_Local, typename Object::Id_Type > current_tags_db
      (transaction->data_index(current_local_tags_file_properties< Object >()));
  Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > > attic_tags_db
      (transaction->data_index(attic_local_tags_file_properties< Object >()));

  Ranges< Tag_Index_Local > ranges = formulate_range_query(attic_ids_by_coarse);
  auto current_tag_it = current_tags_db.range_begin(ranges);
  auto attic_tag_it = attic_tags_db.range_begin(ranges);
  for (typename std::map< uint32, std::vector< Attic< typename Object::Id_Type > > >::const_iterator
      it = attic_ids_by_coarse.begin(); it != attic_ids_by_coarse.end(); ++it)
    collect_attic_tags(tags_by_id, current_tags_db, current_tag_it, attic_tags_db, attic_tag_it,
               attic_ids_by_coarse, it->first, lower_id_bound, upper_id_bound);
}


template< typename Index, typename Object >
Tag_Store< Index, Object >::~Tag_Store()
{
  delete items_db;
  delete tag_it;
  delete attic_items_db;
  delete attic_tag_it;
}


template< typename Index, typename Object >
const std::vector< std::pair< std::string, std::string > >*
    Tag_Store< Index, Object >::get(const Index& index, const Object& elem)
{
  if (use_index && !(stored_index == Index(index.val() & 0x7fffff00)))
  {
    if (Index(index.val() & 0x7fffff00) < stored_index)
    {
      delete tag_it;
      tag_it = new typename Block_Backend< Tag_Index_Local, typename Object::Id_Type >::Range_Iterator(
          items_db->range_begin(ranges));
      if (attic_items_db)
      {
        delete attic_tag_it;
        attic_tag_it = new typename Block_Backend< Tag_Index_Local, Attic< typename Object::Id_Type > >::Range_Iterator(
            attic_items_db->range_begin(ranges));
      }
    }

    tags_by_id.clear();
    stored_index = Index(index.val() & 0x7fffff00);
    if (attic_items_db)
      collect_attic_tags< typename Object::Id_Type >(tags_by_id, *items_db, *tag_it, *attic_items_db, *attic_tag_it,
          attic_ids_by_coarse[stored_index.val()], stored_index.val());
    else
      collect_tags< typename Object::Id_Type >(tags_by_id, *items_db, *tag_it,
          ids_by_coarse[stored_index.val()], stored_index.val());
  }

  auto it = tags_by_id.find(elem.id);
  if (it != tags_by_id.end())
    return &it->second;
  auto rit = refs_by_id.find(elem.id);
  if (rit == refs_by_id.end())
    return 0;
  std::vector< std::pair< std::string, std::string > >& tags = tags_by_id[elem.id];
  for (Tag_List::const_iterator tit = rit->second.begin(); tit != rit->second.end(); ++tit)
    tags.push_back(std::make_pair(tit->first, tit->second));
  return &tags;
}


template< typename Index, typename Object >
const Tag_List* Tag_Store< Index, Object >::get_refs(const Index& index, const Object& elem)
{
  if (!refs_by_id.empty())
  {
    auto rit = refs_by_id.find(elem.id);
    return rit == refs_by_id.end() ? 0 : &rit->second;
  }
  const std::vector< std::pair< std::string, std::string > >* tags = get(index, elem);
  if (!tags)
    return 0;
  make_tag_list(*tags, scratch);
  return &scratch;
}


#endif
