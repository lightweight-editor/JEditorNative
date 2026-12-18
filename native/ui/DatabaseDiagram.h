#pragma once

#include "core/Database.h"
#include "syntax/PythonDiagram.h"

namespace je {

/// 把 Schema 查詢的結果（表格、欄位、型別、主鍵、參照表格、參照欄位）轉成實體關聯圖：每個表格一個方塊，
/// 欄位在第一格、外鍵在第二格，箭頭指向被參照的表格。結果之外的表格成為虛線方塊。
/// Turn a Schema result (table, column, type, primary key, referenced table, referenced column) into an
/// entity-relationship diagram: one box per table, columns in the first compartment and foreign keys in
/// the second, with arrows to the referenced tables. Tables outside the result become dashed boxes.
ClassDiagram databaseDiagram(const DatabaseResult& schema);

}  // namespace je
