-- Child-plan marker position on the parent plan (normalized 0..1). The values
-- are only meaningful when parent_plan_uuid is set; the defaults keep a newly
-- nested plan at the center of its parent until an operator drags it.

-- migrate:up

ALTER TABLE operator_floor_plans
ADD COLUMN parent_x REAL NOT NULL DEFAULT 0.5
CHECK (parent_x >= 0.0 AND parent_x <= 1.0);

ALTER TABLE operator_floor_plans
ADD COLUMN parent_y REAL NOT NULL DEFAULT 0.5
CHECK (parent_y >= 0.0 AND parent_y <= 1.0);

-- migrate:down

ALTER TABLE operator_floor_plans DROP COLUMN parent_y;
ALTER TABLE operator_floor_plans DROP COLUMN parent_x;
