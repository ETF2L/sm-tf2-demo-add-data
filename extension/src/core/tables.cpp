// Copyright 2026 ETF2L Contributors, Dave

#include "core/tables.h"

#include <algorithm>

namespace add {

int RoundKeyLimit(int wanted)
{
	int limit = kMinKeyLimit;
	while (limit < wanted && limit < kMaxKeyLimit)
		limit *= 2;
	return limit;
}

bool TableState::Apply(const DemoName &key, const RecordData &data)
{
	if (data.Bytes().empty()) {
		values_.erase(key);
		return true;
	}
	auto known = values_.find(key);
	if (known != values_.end()) {
		known->second = data;
		return true;
	}
	if (static_cast<int>(values_.size()) >= keyLimit_)
		return false;
	values_.emplace(key, data);
	return true;
}

DeclaredTable *TableRegistry::Declare(const DemoName &name, int keyLimit, bool isStateful)
{
	if (IsDeclared(name))
		return nullptr;
	std::optional<TableState> state;
	if (isStateful)
		state.emplace(keyLimit);
	tables_.push_back(std::make_unique<DeclaredTable>(DeclaredTable{nextId_++, name, keyLimit, std::move(state)}));
	return tables_.back().get();
}

void TableRegistry::Remove(const DeclaredTable *table)
{
	auto owned = std::find_if(tables_.begin(), tables_.end(),
	                          [table](const std::unique_ptr<DeclaredTable> &entry) { return entry.get() == table; });
	if (owned != tables_.end())
		tables_.erase(owned);
}

bool TableRegistry::IsDeclared(const DemoName &name) const
{
	return std::any_of(tables_.begin(), tables_.end(),
	                   [&name](const std::unique_ptr<DeclaredTable> &table) { return table->name == name; });
}

DeclaredTable *TableRegistry::Find(uint64_t id) const
{
	for (const std::unique_ptr<DeclaredTable> &table : tables_) {
		if (table->id == id)
			return table.get();
	}
	return nullptr;
}

std::vector<const DeclaredTable *> TableRegistry::InDeclarationOrder() const
{
	std::vector<const DeclaredTable *> tables;
	for (const std::unique_ptr<DeclaredTable> &table : tables_)
		tables.push_back(table.get());
	return tables;
}

} // namespace add
