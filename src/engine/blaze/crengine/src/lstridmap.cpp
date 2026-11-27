/*******************************************************

   CoolReader Engine DOM Tree

   LDOMNodeIdMap.cpp:  Name to Id map

   (c) Vadim Lopatin, 2000-2006
   This source code is distributed under the terms of
   GNU General Public License
   See LICENSE file for details

*******************************************************/

#include "crsetup.h"

#include "../include/lstridmap.h"
#include "../include/dtddef.h"
#include "../include/lvtinydom.h"
#include <algorithm>
#include <memory>
#include <string.h>

LDOMNameIdMapItem::LDOMNameIdMapItem(lUInt16 _id, const lString32 & _value, const css_elem_def_props_t * _data)
    : id(_id), value(_value)
{
	if ( _data ) {
        data = new css_elem_def_props_t();
		*data = *_data;
	} else
		data = NULL;
}

LDOMNameIdMapItem::LDOMNameIdMapItem(LDOMNameIdMapItem & item)
    : id(item.id), value(item.value)
{
	if ( item.data ) {
		data = new css_elem_def_props_t();
		*data = *item.data;
	} else {
		data = NULL;
	}
}


static const char id_map_item_magic[] = "IDMI";

/// serialize to byte array
void LDOMNameIdMapItem::serialize( SerialBuf & buf )
{
    if ( buf.error() )
        return;
	buf.putMagic( id_map_item_magic );
	buf << id;
	buf << value;
	if ( data ) {
		buf << (lUInt8)1;
		buf << (lUInt8)data->display;
		buf << (lUInt8)data->white_space;
		buf << data->allow_text;
		buf << data->is_object;
	} else {
		buf << (lUInt8)0;
	}
}

/// deserialize from byte array
LDOMNameIdMapItem * LDOMNameIdMapItem::deserialize( SerialBuf & buf )
{
    if ( buf.error() )
        return NULL;
	if ( !buf.checkMagic( id_map_item_magic ) )
        return NULL;
	lUInt16 id;
	lString32 value;
	lUInt8 flgData;
    buf >> id >> value >> flgData;
    if ( id>=MAX_TYPE_ID )
        return NULL;
    if ( flgData ) {
        css_elem_def_props_t props;
        lUInt8 display;
        lUInt8 white_space;
        buf >> display >> white_space >> props.allow_text >> props.is_object;
        if ( display > css_d_none || white_space > css_ws_break_spaces )
            return NULL;
        props.display = (css_display_t)display;
        props.white_space = (css_white_space_t)white_space;
    	return new LDOMNameIdMapItem(id, value, &props);
    }
   	return new LDOMNameIdMapItem(id, value, NULL);
}

LDOMNameIdMapItem::~LDOMNameIdMapItem()
{
	if ( data )
		delete data;
}

static const char id_map_magic[] = "IMAP";

/// serialize to byte array (pointer will be incremented by number of bytes written)
void LDOMNameIdMap::serialize( SerialBuf & buf )
{
    if ( buf.error() )
        return;
    if (!m_sorted)
        Sort();
    int start = buf.pos();
	buf.putMagic( id_map_magic );
    buf << m_count;
    size_t cursor = 0;
    while (auto *item = nextItem(cursor))
        item->serialize(buf);
    buf.putCRC( buf.pos() - start );
    m_changed = false;
}

/// deserialize from byte array (pointer will be incremented by number of bytes read)
bool LDOMNameIdMap::deserialize( SerialBuf & buf )
{
    if ( buf.error() )
        return false;
    int start = buf.pos();
    if ( !buf.checkMagic( id_map_magic ) ) {
        buf.seterror();
        return false;
    }
    Clear();
    lUInt16 count;
    buf >> count;
    if ( count>m_size )
        growNativeTables(count);
    for ( int i=0; i<count; i++ ) {
        LDOMNameIdMapItem * item = LDOMNameIdMapItem::deserialize(buf);
        if ( !item || findItem(item->id) ) { // invalid entry
            if ( item )
                delete item;
            buf.seterror();
            return false;
        }
        AddItem( item );
    }
    m_sorted = false;
    buf.checkCRC( buf.pos() - start );
    m_changed = false;
    if (!m_sorted)
        Sort();
    return !buf.error();
}


LDOMNameIdMap::LDOMNameIdMap(lUInt16 maxId)
{
    m_size = maxId+1;
    m_count = 0;
    auto byId = std::make_unique<LDOMNameIdMapItem *[]>(m_size);
    auto byName = std::make_unique<LDOMNameIdMapItem *[]>(m_size);
    m_by_id = byId.release();
    m_by_name = byName.release();
    m_sorted = true;
    m_changed = false;
}

/// Copy constructor
LDOMNameIdMap::LDOMNameIdMap( LDOMNameIdMap & map )
{
    m_changed = false;
    m_size = map.m_size;
    m_count = map.m_count;
    m_sorted = map.m_sorted;
    auto byId = std::make_unique<LDOMNameIdMapItem *[]>(m_size);
    auto byName = std::make_unique<LDOMNameIdMapItem *[]>(m_size);
    // Blaze: both indexes point to the same live item. Slots past m_count
    // are no longer in the table after Clear or cache restoration.
    size_t copied = 0;
    try {
        for (; copied < m_count; ++copied) {
            auto *item = new LDOMNameIdMapItem(*map.m_by_name[copied]);
            byName[copied] = item;
            byId[item->id] = item;
        }
    } catch (...) {
        for (size_t i = 0; i < copied; ++i)
            delete byName[i];
        throw;
    }
    m_by_id = byId.release();
    m_by_name = byName.release();
}

LDOMNameIdMap::~LDOMNameIdMap()
{
    Clear();
    delete[] m_by_name;
    delete[] m_by_id;
}

LDOMNameIdMapItem *LDOMNameIdMap::nextItem(size_t &cursor) const
{
    while (cursor < m_size) {
        if (auto *item = m_by_id[cursor++])
            return item;
    }
    return nullptr;
}

// Blaze: the table arrays were allocated with new[]. Grow them using the same
// allocator and copy only live entries in the name index.
void LDOMNameIdMap::growNativeTables(size_t size)
{
    auto byId = std::make_unique<LDOMNameIdMapItem *[]>(size);
    auto byName = std::make_unique<LDOMNameIdMapItem *[]>(size);
    std::copy_n(m_by_id, m_size, byId.get());
    std::copy_n(m_by_name, m_count, byName.get());
    delete[] m_by_id;
    delete[] m_by_name;
    m_by_id = byId.release();
    m_by_name = byName.release();
    m_size = size;
}

static int compare_items( const void * item1, const void * item2 )
{
    return (*((LDOMNameIdMapItem **)item1))->value.compare( (*((LDOMNameIdMapItem **)item2))->value );
}

void LDOMNameIdMap::Sort()
{
    if (m_count>1)
        qsort( m_by_name, m_count, sizeof(LDOMNameIdMapItem*), compare_items );
    m_sorted = true;
}

const LDOMNameIdMapItem * LDOMNameIdMap::findItem( const lChar32 * name )
{
    if (m_count==0 || !name || !*name)
        return NULL;
    if (!m_sorted)
        Sort();
    lUInt16 a, b, c;
    int r;
    a = 0;
    b = m_count;
    for (;;) {
        c = (a + b)>>1;
        r = lStr_cmp( name, m_by_name[c]->value.c_str() );
        if (r == 0)
            return m_by_name[c]; // found
        if (b==a+1)
            return NULL; // not found
        if (r>0) {
            a = c;
        } else {
            b = c;
        }
    }
}

const LDOMNameIdMapItem * LDOMNameIdMap::findItem( const lChar8 * name )
{
    if (m_count==0 || !name || !*name)
        return NULL;
    if (!m_sorted)
        Sort();
    lUInt16 a, b, c;
    int r;
    a = 0;
    b = m_count;
    for (;;) {
        c = (a + b)>>1;
        r = lStr_cmp( name, m_by_name[c]->value.c_str() );
        if (r == 0)
            return m_by_name[c]; // found
        if (b==a+1)
            return NULL; // not found
        if (r>0) {
            a = c;
        } else {
            b = c;
        }
    }
}

void LDOMNameIdMap::AddItem( LDOMNameIdMapItem * item )
{
    std::unique_ptr<LDOMNameIdMapItem> owned(item);
    if (!owned || item->id == 0)
        return;
    if (item->id>=m_size)
        growNativeTables(std::max(size_t(item->id) + 16, m_size + m_size / 2));
    if (m_by_id[item->id] != NULL)
        return; // already exists
    m_by_id[item->id] = owned.release();
    // Blaze: keep a sorted name index sorted. Upstream sorts the whole index again for
    // each new name, which takes minutes for a document with tens of thousands of names.
    if (m_sorted) {
        LDOMNameIdMapItem ** end = m_by_name + m_count;
        LDOMNameIdMapItem ** position = std::upper_bound(m_by_name, end, item,
            [](const LDOMNameIdMapItem * a, const LDOMNameIdMapItem * b) { return a->value.compare(b->value) < 0; });
        std::copy_backward(position, end, end + 1);
        *position = item;
        m_count++;
    } else {
        m_by_name[m_count++] = item;
    }
    if (!m_changed) {
        m_changed = true;
        //CRLog::trace("new ID for %s is %d", LCSTR(item->value), item->id);
    }
}

void LDOMNameIdMap::AddItem( lUInt16 id, const lString32 & value, const css_elem_def_props_t * data )
{
    if (id==0)
        return;
    LDOMNameIdMapItem * item = new LDOMNameIdMapItem( id, value, data );
    AddItem( item );
}


void LDOMNameIdMap::Clear()
{
    for (lUInt16 i = 0; i<m_count; i++)
    {
        delete m_by_name[i];
        m_by_name[i] = nullptr;
    }
    memset( m_by_id, 0, sizeof(LDOMNameIdMapItem *)*m_size);
    m_count = 0;
}

void LDOMNameIdMap::dumpUnknownItems( FILE * f, int start_id )
{
    size_t cursor = start_id;
    while (auto *item = nextItem(cursor)) {
        lString8 s8(item->value.c_str());
        fprintf(f, "%d %s\n", item->id, s8.c_str());
    }
}

lString32 LDOMNameIdMap::getUnknownItems( int start_id )
{
    lString32 items;
    size_t cursor = start_id;
    while (auto *item = nextItem(cursor)) {
        if (!items.empty())
            items << " ";
        items << item->value;
    }
    return items;
}
