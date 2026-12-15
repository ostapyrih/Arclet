package java.util;

/** UTC calendar fields for the Arclet CLDC subset. */
public final class Calendar {
  public static final int YEAR = 1;
  public static final int MONTH = 2;
  public static final int DATE = 5;
  public static final int DAY_OF_MONTH = DATE;
  public static final int DAY_OF_WEEK = 7;
  public static final int AM_PM = 9;
  public static final int HOUR = 10;
  public static final int HOUR_OF_DAY = 11;
  public static final int MINUTE = 12;
  public static final int SECOND = 13;
  public static final int MILLISECOND = 14;

  private static final int MILLIS_PER_DAY = 86400000;
  private long time;

  private Calendar(long time) { this.time = time; }

  public static Calendar getInstance() { return new Calendar(System.currentTimeMillis()); }

  public Date getTime() { return new Date(time); }

  public void setTime(Date date) { time = date.getTime(); }

  public int get(int field) {
    int millis = (int)(time % MILLIS_PER_DAY);
    if (millis < 0) millis += MILLIS_PER_DAY;
    int hour = millis / 3600000;
    switch (field) {
      case AM_PM: return hour / 12;
      case HOUR: return hour % 12;
      case HOUR_OF_DAY: return hour;
      case MINUTE: return millis / 60000 % 60;
      case SECOND: return millis / 1000 % 60;
      case MILLISECOND: return millis % 1000;
    }

    long day = time / MILLIS_PER_DAY;
    if (time < 0 && millis != 0) --day;
    if (field == DAY_OF_WEEK) {
      // 1970-01-01 was Thursday; Calendar numbers Sunday as 1.
      return (int)(((day + 4) % 7 + 7) % 7) + 1;
    }

    // Count Gregorian 400-year cycles from March of year 0. Starting the
    // year in March puts the leap day at the end of each cycle's leap years.
    long marchDay = day + 719468;
    long era = (marchDay >= 0 ? marchDay : marchDay - 146096) / 146097;
    int dayOfEra = (int)(marchDay - era * 146097);
    int yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    int dayOfYear = dayOfEra - (yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100);
    int monthFromMarch = (5 * dayOfYear + 2) / 153;
    switch (field) {
      case YEAR:
        int year = (int)(era * 400 + yearOfEra) + (monthFromMarch >= 10 ? 1 : 0);
        return year > 0 ? year : 1 - year;
      case MONTH: return (monthFromMarch + 2) % 12;
      case DATE: return dayOfYear - (153 * monthFromMarch + 2) / 5 + 1;
      default: throw new IllegalArgumentException();
    }
  }
}
